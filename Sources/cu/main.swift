// cu：ComputerUse 的命令行（手动测试与 Mac 回传自检用）。坐标均为全局屏幕点（左上角为原点）。
import AppKit
import ComputerUse
import Foundation

let usage = """
用法：cu <命令> [参数]
  permissions [--request]            查看 / 申请录屏与辅助功能权限
  apps                               列出运行中的 App
  windows [--app 名称]               列出窗口（id、位置、标题）
  screenshot [--app 名称|--window id|--display n] [-o 文件.png] [--max-width 1600]
  ax [--app 名称] [--depth 8] [--max 600] [--filter 文字] [--menu]   无障碍树
  ocr [--app 名称]                   识别文字（坐标为截图像素）
  pixel X Y                          读取屏幕某点的颜色
  click X Y [--right] [--double] [--background]
  move X Y | drag X1 Y1 X2 Y2 | scroll DX DY [--at X,Y]
  type 文本 [--app 名称] [--background]
  key 组合键 [--app 名称] [--background]   例如 cmd+l、return、shift+tab
  open-app 名称 | open-url URL
  clipboard [get | set 文本]
  approvals [list | revoke bundle-id]
  selftest [--e2e] [--report 文件]   自检；--e2e 启动 cu-testbench 做端到端测试
"""

var args = Array(CommandLine.arguments.dropFirst())
guard let cmd = args.first else {
    print(usage)
    exit(0)
}
args.removeFirst()

@MainActor
func opt(_ name: String) -> String? {
    guard let i = args.firstIndex(of: name), i + 1 < args.count else { return nil }
    return args[i + 1]
}
@MainActor
func flag(_ name: String) -> Bool { args.contains(name) }
@MainActor
func positional() -> [String] {
    var out: [String] = []
    var skip = false
    for (i, a) in args.enumerated() {
        if skip {
            skip = false
            continue
        }
        if a.hasPrefix("--") || a == "-o" {
            let valueless = ["--request", "--right", "--double", "--background", "--menu", "--e2e"]
            if !valueless.contains(a), i + 1 < args.count { skip = true }
            continue
        }
        out.append(a)
    }
    return out
}
@MainActor
func num(_ s: String?) throws -> Double {
    guard let s = s, let v = Double(s) else { throw CUError.invalid("需要数字") }
    return v
}
@MainActor
func fail(_ e: Error) -> Never {
    FileHandle.standardError.write(((e as? CUError)?.description ?? "\(e)").data(using: .utf8)! + Data("\n".utf8))
    exit(1)
}

NSApplication.shared.setActivationPolicy(.accessory)
var options = Session.Options()
options.requireApproval = false  // 命令行由人直接操作，不弹授权窗；终端等仍然拒绝
options.overlay = false
options.detectTakeover = false
let session = Session(options: options)

do {
    let pos = positional()
    switch cmd {
    case "permissions":
        if flag("--request") { Permissions.request() }
        print(Permissions.summary())
    case "apps":
        for a in Apps.running() {
            print("\(a.pid)\t\(a.active ? "*" : " ")\(a.name)\t\(a.bundleID ?? "")")
        }
    case "windows":
        let pid = try opt("--app").map { name -> Int32 in
            guard let a = Apps.find(name) else { throw CUError.notFound(name) }
            return a.processIdentifier
        }
        for w in Apps.windows(pid: pid) where w.layer == 0 {
            print(String(format: "%u\t%@\t(%.0f,%.0f,%.0f,%.0f)\t%@", w.id, w.app, w.frame.minX, w.frame.minY,
                         w.frame.width, w.frame.height, w.title))
        }
    case "screenshot":
        let shot = try await session.screenshot(app: opt("--app"), window: opt("--window").flatMap { UInt32($0) },
                                                display: opt("--display").flatMap { Int($0) },
                                                maxWidth: opt("--max-width").flatMap { Int($0) } ?? 1600)
        let path = opt("-o") ?? "screenshot.png"
        try shot.png().write(to: URL(fileURLWithPath: path))
        print("已保存 \(path)：\(shot.width)×\(shot.height)，\(shot.source)，每像素 \(String(format: "%.3f", shot.pointsPerPixel)) 点")
    case "ax":
        print(try session.axTree(app: opt("--app"), maxDepth: Int(opt("--depth") ?? "") ?? 8,
                                 maxNodes: Int(opt("--max") ?? "") ?? 600, filter: opt("--filter"), menuBar: flag("--menu")))
    case "ocr":
        for b in try await session.ocr(app: opt("--app")) {
            print(String(format: "%@\t@(%.0f,%.0f,%.0f,%.0f)\t%.2f", b.text, b.rect.minX, b.rect.minY, b.rect.width,
                         b.rect.height, b.confidence))
        }
    case "pixel":
        let p = CGPoint(x: try num(pos.first), y: try num(pos.dropFirst().first))
        let shot = try await Capture.display(index: 0, maxWidth: nil, showsCursor: false)
        let ip = shot.toImage(p)
        guard let c = ImageCodec.pixel(shot.image, x: Int(ip.x), y: Int(ip.y)) else { throw CUError.invalid("坐标超出屏幕") }
        print(String(format: "#%02X%02X%02X", c.r, c.g, c.b))
    case "click":
        let p = CGPoint(x: try num(pos.first), y: try num(pos.dropFirst().first))
        print(try session.click(p, button: flag("--right") ? .right : .left, count: flag("--double") ? 2 : 1,
                                background: flag("--background")))
    case "move":
        print(try session.move(CGPoint(x: try num(pos.first), y: try num(pos.dropFirst().first))))
    case "drag":
        let v = try pos.prefix(4).map { try num($0) }
        guard v.count == 4 else { throw CUError.invalid("drag X1 Y1 X2 Y2") }
        print(try session.drag(CGPoint(x: v[0], y: v[1]), CGPoint(x: v[2], y: v[3])))
    case "scroll":
        let at = opt("--at").flatMap { s -> CGPoint? in
            let p = s.split(separator: ",").compactMap { Double($0) }
            return p.count == 2 ? CGPoint(x: p[0], y: p[1]) : nil
        }
        print(try session.scroll(dx: Int(try num(pos.first)), dy: Int(try num(pos.dropFirst().first)), at: at))
    case "type":
        guard let text = pos.first else { throw CUError.invalid("type 文本") }
        print(try await session.type(text, app: opt("--app"), background: flag("--background")))
    case "key":
        guard let combo = pos.first else { throw CUError.invalid("key 组合键") }
        print(try await session.key(combo, app: opt("--app"), background: flag("--background")))
    case "open-app":
        guard let name = pos.first else { throw CUError.invalid("open-app 名称") }
        print(try await session.openApp(name))
    case "open-url":
        guard let u = pos.first else { throw CUError.invalid("open-url URL") }
        print(try session.openURL(u))
    case "clipboard":
        if pos.first == "set", pos.count >= 2 {
            Clipboard.set(pos[1])
            print("已写入剪贴板")
        } else {
            print(Clipboard.get() ?? "")
        }
    case "approvals":
        if pos.first == "revoke", pos.count >= 2 {
            Approvals.shared.revoke(pos[1])
            print("已撤销 \(pos[1])")
        } else {
            for (k, v) in Approvals.shared.list().sorted(by: { $0.key < $1.key }) { print("\(k)\t\(v)") }
        }
    case "selftest":
        let ok = await SelfTest.run(e2e: flag("--e2e"), report: opt("--report"))
        exit(ok ? 0 : 1)
    case "help", "--help", "-h":
        print(usage)
    default:
        print(usage)
        exit(2)
    }
} catch {
    fail(error)
}
exit(0)
