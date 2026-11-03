import AppKit
import ComputerUse
import Foundation

/// cu selftest：不依赖界面的检查 + （--e2e）启动 cu-testbench 做真实的点击、输入、滚动、截图、OCR、急停测试。
@MainActor
enum SelfTest {
    static var lines: [String] = []
    static var failures = 0

    static func check(_ name: String, _ ok: Bool, _ detail: String = "") {
        let line = "\(ok ? "[通过]" : "[失败]") \(name)\(detail.isEmpty ? "" : "：" + detail)"
        lines.append(line)
        print(line)
        if !ok { failures += 1 }
    }

    static func sleep(_ s: Double) async { try? await Task.sleep(nanoseconds: UInt64(s * 1e9)) }

    static func readLog(_ path: String) -> [String: Any] {
        guard let d = try? Data(contentsOf: URL(fileURLWithPath: path)),
              let o = try? JSONSerialization.jsonObject(with: d) as? [String: Any]
        else { return [:] }
        return o
    }

    static func run(e2e: Bool, report: String?) async -> Bool {
        lines = []
        failures = 0
        check("组合键解析", (try? Input.parseCombo("cmd+shift+t")) != nil && (try? Input.parseCombo("hyper+x")) == nil)
        check("终端在拒绝名单中", Approvals.blocked.contains("com.apple.Terminal"))
        let shotMap = Shot(image: CGImage.blank, origin: CGPoint(x: 100, y: 50), pointsPerPixel: 0.5, source: "测试")
        let sp = shotMap.toScreen(CGPoint(x: 20, y: 40))
        check("截图坐标换算", sp == CGPoint(x: 110, y: 70), "\(sp)")
        check("录屏权限", Permissions.screenRecording, Permissions.screenRecording ? "" : Permissions.summary())
        check("辅助功能权限", Permissions.accessibility, Permissions.accessibility ? "" : Permissions.summary())
        check("运行中的 App 列表", !Apps.running().isEmpty)
        if Permissions.screenRecording {
            do {
                let s = try await Capture.display(index: 0, maxWidth: 800)
                check("整屏截图", s.width == 800 || s.width < 800, "\(s.width)×\(s.height)")
            } catch { check("整屏截图", false, "\(error)") }
        }
        if e2e { await endToEnd() }
        if let r = report {
            let text = lines.joined(separator: "\n") + "\n通过 \(lines.count - failures)，失败 \(failures)\n"
            try? text.write(toFile: r, atomically: true, encoding: .utf8)
        }
        print("通过 \(lines.count - failures)，失败 \(failures)")
        return failures == 0
    }

    static func endToEnd() async {
        guard Permissions.screenRecording, Permissions.accessibility else {
            check("端到端测试", false, "需要先授予录屏与辅助功能权限")
            return
        }
        let exe = Bundle.main.executableURL?.deletingLastPathComponent().appendingPathComponent("cu-testbench")
        guard let bench = exe, FileManager.default.fileExists(atPath: bench.path) else {
            check("找到 cu-testbench", false, "应与 cu 在同一目录")
            return
        }
        let log = NSTemporaryDirectory() + "cu-testbench-\(ProcessInfo.processInfo.processIdentifier).json"
        try? FileManager.default.removeItem(atPath: log)
        let proc = Process()
        proc.executableURL = bench
        proc.arguments = ["--log", log]
        do { try proc.run() } catch {
            check("启动 cu-testbench", false, "\(error)")
            return
        }
        defer { proc.terminate() }
        var win: WindowInfo?
        for _ in 0..<50 {
            await sleep(0.2)
            if let w = Apps.mainWindow(pid: proc.processIdentifier) {
                win = w
                break
            }
        }
        guard let w = win else {
            check("测试窗口出现", false)
            return
        }
        check("测试窗口出现", true, "窗口 \(w.id) \(Int(w.frame.width))×\(Int(w.frame.height))")
        if let app = NSRunningApplication(processIdentifier: proc.processIdentifier) { Apps.activate(app) }
        await sleep(0.6)

        var opts = Session.Options()
        opts.requireApproval = false
        opts.overlay = true
        let s = Session(options: opts)
        let name = String(proc.processIdentifier)

        // 截图与 OCR
        do {
            let shot = try await s.screenshot(app: name, maxWidth: nil)
            check("窗口截图（遮挡也能截）", shot.width > 300, "\(shot.width)×\(shot.height)")
            let texts = try await s.ocr()
            let found = texts.contains { $0.text.contains("测试台") }
            check("OCR 识别中文标题", found, texts.prefix(6).map { $0.text }.joined(separator: " / "))
        } catch { check("截图 / OCR", false, "\(error)") }

        // 无障碍树：找按钮、文本框、色块
        var buttonFrame: CGRect?, fieldFrame: CGRect?, boxFrame: CGRect?, buttonID: String?
        do {
            let tree = try s.axTree(app: name)
            for line in tree.split(separator: "\n") {
                let l = String(line)
                func frame() -> CGRect? {
                    guard let a = l.range(of: "@("), let b = l[a.upperBound...].firstIndex(of: ")") else { return nil }
                    let v = l[a.upperBound..<b].split(separator: ",").compactMap { Double($0) }
                    return v.count == 4 ? CGRect(x: v[0], y: v[1], width: v[2], height: v[3]) : nil
                }
                if l.contains("AXButton") && l.contains("点我") {
                    buttonFrame = frame()
                    if let a = l.firstIndex(of: "["), let b = l.firstIndex(of: "]") { buttonID = String(l[l.index(after: a)..<b]) }
                }
                if l.contains("AXTextField") { fieldFrame = frame() }
                if l.contains("色块") { boxFrame = frame() }
            }
            check("无障碍树找到按钮 / 文本框 / 色块", buttonFrame != nil && fieldFrame != nil && boxFrame != nil,
                  "\(buttonFrame.map { "\($0)" } ?? "无") \(fieldFrame.map { "\($0)" } ?? "无")")
        } catch { check("无障碍树", false, "\(error)") }

        // 前台点击
        if let f = buttonFrame {
            _ = try? s.click(CGPoint(x: f.midX, y: f.midY))
            await sleep(0.5)
            check("前台点击按钮", (readLog(log)["clicks"] as? Int ?? 0) >= 1, "clicks=\(readLog(log)["clicks"] ?? "?")")
        }
        // 输入中文与组合键
        if let f = fieldFrame {
            _ = try? s.click(CGPoint(x: f.midX, y: f.midY))
            await sleep(0.3)
            _ = try? await s.type("Nerdle 你好 12+34=46")
            await sleep(0.5)
            let t = readLog(log)["text"] as? String ?? ""
            check("输入中英文", t == "Nerdle 你好 12+34=46", "“\(t)”")
            _ = try? await s.key("cmd+a")
            _ = try? await s.type("abc")
            await sleep(0.4)
            let t2 = readLog(log)["text"] as? String ?? ""
            check("组合键 ⌘A 后改写", t2 == "abc", "“\(t2)”")
        }
        // 后台按下（AX，不移动光标）
        if let id = buttonID {
            let before = readLog(log)["clicks"] as? Int ?? 0
            _ = try? s.axTree(app: name)
            let r = (try? s.axAction(id: id)) ?? "失败"
            await sleep(0.4)
            let after = readLog(log)["clicks"] as? Int ?? 0
            check("无障碍动作 AXPress", after == before + 1, r)
        }
        if let f = buttonFrame {
            let before = readLog(log)["clicks"] as? Int ?? 0
            let mouse = Input.mouseLocation
            let r = (try? s.click(CGPoint(x: f.midX, y: f.midY), background: true)) ?? "失败"
            await sleep(0.4)
            let after = readLog(log)["clicks"] as? Int ?? 0
            let moved = hypot(Input.mouseLocation.x - mouse.x, Input.mouseLocation.y - mouse.y)
            check("后台点击（命中测试 + AXPress，不动光标）", after == before + 1 && moved < 2, r)
        }
        // 色块：点击变色，截图取色验证
        if let f = boxFrame {
            do {
                let shot1 = try await s.screenshot(app: name, maxWidth: nil)
                let c1 = shot1.toImage(CGPoint(x: f.midX, y: f.midY))
                let p1 = ImageCodec.pixel(shot1.image, x: Int(c1.x), y: Int(c1.y))
                _ = try s.click(CGPoint(x: f.midX, y: f.midY))
                await sleep(0.5)
                let shot2 = try await s.screenshot(app: name, maxWidth: nil)
                let p2 = ImageCodec.pixel(shot2.image, x: Int(c1.x), y: Int(c1.y))
                let changed = readLog(log)["color"] as? String == "purple"
                check("点击色块后变色（日志）", changed)
                if let a = p1, let b = p2 {
                    check("截图取色看到颜色变化", abs(a.r - b.r) + abs(a.g - b.g) + abs(a.b - b.b) > 60,
                          String(format: "#%02X%02X%02X → #%02X%02X%02X", a.r, a.g, a.b, b.r, b.g, b.b))
                }
            } catch { check("色块", false, "\(error)") }
        }
        // 滚动
        if let f = fieldFrame, let win = Apps.mainWindow(pid: proc.processIdentifier) {
            let p = CGPoint(x: win.frame.minX + 370, y: win.frame.maxY - 140)
            _ = f
            let before = readLog(log)["scroll"] as? Double ?? 0
            _ = try? s.scroll(dx: 0, dy: -300, at: p)
            await sleep(0.6)
            let after = readLog(log)["scroll"] as? Double ?? 0
            check("滚动", abs(after - before) > 20, "\(before) → \(after)")
        }
        // 急停与接管
        EmergencyStop.shared.trigger()
        var stopped = false
        do { _ = try s.move(CGPoint(x: w.frame.midX, y: w.frame.midY)) } catch CUError.stopped { stopped = true } catch {}
        check("急停后拒绝操作", stopped)
        s.resume()
        var opts2 = Session.Options()
        opts2.requireApproval = false
        opts2.detectTakeover = true
        let s2 = Session(options: opts2)
        _ = try? s2.move(CGPoint(x: w.frame.midX, y: w.frame.midY))
        Input.move(to: CGPoint(x: w.frame.midX + 80, y: w.frame.midY + 40))  // 模拟用户移动鼠标
        var took = false
        do { _ = try s2.move(CGPoint(x: w.frame.midX, y: w.frame.midY)) } catch CUError.takeover { took = true } catch {}
        check("检测到用户接管", took)
        Overlay.shared.hide()
    }
}

extension CGImage {
    static var blank: CGImage {
        let ctx = CGContext(data: nil, width: 2, height: 2, bitsPerComponent: 8, bytesPerRow: 0,
                            space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
        return ctx.makeImage()!
    }
}
