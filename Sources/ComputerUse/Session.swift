import AppKit
import CoreGraphics
import Foundation

/// 一次 Computer Use 会话：把截图、无障碍树、OCR、鼠标键盘串起来，并在每个动作前做安全检查
/// （急停、用户接管、按 App 授权）。命令行 cu 与 MCP 服务器 cu-mcp 共用。
@MainActor
public final class Session {
    public struct Options {
        public var requireApproval = true  // 首次操作某个 App 时询问
        public var overlay = true  // 显示悬浮指示层
        public var detectTakeover = true  // 用户移动鼠标就暂停
        public init() {}
    }

    enum Source {
        case display(Int)
        case window(UInt32)
    }

    public var options: Options
    public private(set) var lastShot: Shot?
    var lastSource: Source?
    var lastAgentPoint: CGPoint?
    var snapshot: AXSnapshot?

    public init(options: Options = Options()) {
        self.options = options
        Overlay.shared.enabled = options.overlay
    }

    // MARK: 安全检查

    func preflight(_ app: NSRunningApplication?) throws {
        if EmergencyStop.shared.stopped { throw CUError.stopped }
        if options.detectTakeover, let last = lastAgentPoint {
            let cur = Input.mouseLocation
            if hypot(cur.x - last.x, cur.y - last.y) > 4 {
                lastAgentPoint = nil
                throw CUError.takeover
            }
        }
        if options.requireApproval, let app = app { try Approvals.shared.check(app) }
    }

    func app(named name: String?) throws -> NSRunningApplication? {
        guard let name = name, !name.isEmpty else { return nil }
        guard let a = Apps.find(name) else { throw CUError.notFound("运行中的 App “\(name)”") }
        return a
    }

    func appUnder(_ p: CGPoint) -> NSRunningApplication? {
        guard let w = Apps.window(at: p) else { return nil }
        return NSRunningApplication(processIdentifier: w.pid)
    }

    func note(_ s: String, at p: CGPoint? = nil) {
        if options.overlay { Overlay.shared.show(s, at: p) }
    }

    public func resume() {
        EmergencyStop.shared.resume()
        lastAgentPoint = nil
    }

    // MARK: 观察

    public func screenshot(app: String? = nil, window: UInt32? = nil, display: Int? = nil,
                           maxWidth: Int? = 1280) async throws -> Shot {
        if EmergencyStop.shared.stopped { throw CUError.stopped }
        let shot: Shot
        if let id = window {
            if let w = Apps.windows(includeOffscreen: true).first(where: { $0.id == id }) {
                try preflight(NSRunningApplication(processIdentifier: w.pid))
            }
            shot = try await Capture.window(id: id, maxWidth: maxWidth)
            lastSource = .window(id)
        } else if let a = try self.app(named: app) {
            try preflight(a)
            guard let w = Apps.mainWindow(pid: a.processIdentifier) else {
                throw CUError.notFound("“\(a.localizedName ?? "?")”的可见窗口")
            }
            shot = try await Capture.window(id: w.id, maxWidth: maxWidth)
            lastSource = .window(w.id)
        } else {
            shot = try await Capture.display(index: display ?? 0, maxWidth: maxWidth)
            lastSource = .display(display ?? 0)
        }
        lastShot = shot
        return shot
    }

    /// 以全分辨率重新截取最近一次截图的来源，裁出截图坐标中的区域。
    public func zoom(_ r: CGRect) async throws -> CGImage {
        guard let last = lastShot, let src = lastSource else { throw CUError.invalid("请先截图") }
        let full: Shot
        switch src {
        case .display(let i): full = try await Capture.display(index: i, maxWidth: nil, showsCursor: false)
        case .window(let id): full = try await Capture.window(id: id, maxWidth: nil)
        }
        let k = CGFloat(full.width) / CGFloat(last.width)
        let rr = CGRect(x: r.minX * k, y: r.minY * k, width: r.width * k, height: r.height * k)
        guard let img = ImageCodec.crop(full.image, rr) else { throw CUError.invalid("区域超出截图范围") }
        return img
    }

    /// 文字识别：对最近一次截图的来源做全分辨率识别，结果换算回该截图的坐标（与 click 一致）。
    public func ocr(app: String? = nil) async throws -> [TextBox] {
        if app != nil || lastShot == nil { _ = try await screenshot(app: app) }
        guard let last = lastShot, let src = lastSource else { throw CUError.invalid("请先截图") }
        let full: Shot
        switch src {
        case .display(let i): full = try await Capture.display(index: i, maxWidth: nil, showsCursor: false)
        case .window(let id): full = try await Capture.window(id: id, maxWidth: nil)
        }
        let k = CGFloat(last.width) / CGFloat(full.width)
        return try OCR.recognize(full.image).map {
            TextBox(text: $0.text, confidence: $0.confidence,
                    rect: CGRect(x: $0.rect.minX * k, y: $0.rect.minY * k, width: $0.rect.width * k, height: $0.rect.height * k))
        }
    }

    public func axTree(app: String? = nil, maxDepth: Int = 8, maxNodes: Int = 600, filter: String? = nil,
                       menuBar: Bool = false) throws -> String {
        let a = try self.app(named: app) ?? Apps.frontmost()
        guard let target = a else { throw CUError.notFound("前台 App") }
        try preflight(target)
        let snap = try AX.snapshot(pid: target.processIdentifier, maxDepth: maxDepth, maxNodes: maxNodes,
                                   includeMenuBar: menuBar)
        snapshot = snap
        var lines: [String] = ["App：\(target.localizedName ?? "?")（pid \(target.processIdentifier)），\(snap.count) 个元素" +
            (snap.truncated ? "（已截断，可加 filter 或增大 max_nodes）" : "") + "；坐标为屏幕点，可直接用于 click(space=screen)"]
        AX.render(snap.root, filter: filter, into: &lines)
        return lines.joined(separator: "\n")
    }

    // MARK: 坐标

    public func resolve(x: Double, y: Double, space: CoordSpace) throws -> CGPoint {
        switch space {
        case .screen: return CGPoint(x: x, y: y)
        case .screenshot:
            guard let s = lastShot else { throw CUError.invalid("还没有截图；请先 screenshot，或使用 space=screen") }
            guard x >= 0, y >= 0, x <= Double(s.width), y <= Double(s.height) else {
                throw CUError.invalid("坐标 (\(Int(x)), \(Int(y))) 超出截图范围 \(s.width)×\(s.height)")
            }
            return s.toScreen(CGPoint(x: x, y: y))
        }
    }

    // MARK: 动作

    public func click(_ p: CGPoint, button: MouseButton = .left, count: Int = 1, background: Bool = false) throws -> String {
        let target = appUnder(p)
        try preflight(target)
        let name = target?.localizedName ?? "桌面"
        if background {
            guard let el = AX.element(at: p) else { throw CUError.notFound("该位置的无障碍元素") }
            guard let pressable = AX.ancestor(el, supporting: "AXPress") else {
                throw CUError.failed("该位置的元素不支持后台点击（AXPress）；请改用前台点击")
            }
            try AX.perform(pressable, action: "AXPress")
            note("后台点击 \(name)：\(AX.describe(pressable))", at: p)
            return "已在后台按下 \(AX.describe(pressable))（\(name)）"
        }
        Input.click(at: p, button: button, count: count)
        lastAgentPoint = p
        note("点击 \(name)", at: p)
        return String(format: "已%@ (%.0f, %.0f)，位于“%@”", count >= 2 ? "双击" : button == .right ? "右键点击" : "点击", p.x, p.y, name)
    }

    public func move(_ p: CGPoint) throws -> String {
        try preflight(nil)
        Input.move(to: p)
        lastAgentPoint = p
        note("移动光标", at: p)
        return String(format: "光标已移到 (%.0f, %.0f)", p.x, p.y)
    }

    public func drag(_ a: CGPoint, _ b: CGPoint) throws -> String {
        try preflight(appUnder(a))
        Input.drag(from: a, to: b)
        lastAgentPoint = b
        note("拖拽", at: b)
        return String(format: "已从 (%.0f, %.0f) 拖到 (%.0f, %.0f)", a.x, a.y, b.x, b.y)
    }

    public func scroll(dx: Int, dy: Int, at p: CGPoint?) throws -> String {
        try preflight(p.flatMap { appUnder($0) } ?? Apps.frontmost())
        Input.scroll(dx: Int32(dx), dy: Int32(dy), at: p)
        if let p = p { lastAgentPoint = p }
        note("滚动", at: p)
        return "已滚动 dx=\(dx) dy=\(dy)"
    }

    /// 键盘目标：指定 App（前台模式先激活它；后台模式按 pid 投递）或当前前台 App。
    func keyboardTarget(_ app: String?, background: Bool) async throws -> (NSRunningApplication, Int32?) {
        if let a = try self.app(named: app) {
            try preflight(a)
            if background { return (a, a.processIdentifier) }
            if !a.isActive {
                Apps.activate(a)
                try await Task.sleep(nanoseconds: 250_000_000)
            }
            return (a, nil)
        }
        guard let f = Apps.frontmost() else { throw CUError.notFound("前台 App") }
        try preflight(f)
        return (f, nil)
    }

    public func type(_ text: String, app: String? = nil, background: Bool = false) async throws -> String {
        let (a, pid) = try await keyboardTarget(app, background: background)
        note("在“\(a.localizedName ?? "?")”中输入")
        Input.type(text, pid: pid)
        return "已在“\(a.localizedName ?? "?")”中输入 \(text.count) 个字符"
    }

    public func key(_ combo: String, app: String? = nil, background: Bool = false) async throws -> String {
        _ = try Input.parseCombo(combo)
        let (a, pid) = try await keyboardTarget(app, background: background)
        note("按键 \(combo)")
        try Input.key(combo, pid: pid)
        return "已在“\(a.localizedName ?? "?")”中按下 \(combo)"
    }

    public func axAction(id: String, action: String = "AXPress") throws -> String {
        guard let snap = snapshot, let el = snap.element(id) else {
            throw CUError.notFound("元素 \(id)（请先调用 ax_tree，元素 id 只在最近一次快照中有效）")
        }
        try preflight(NSRunningApplication(processIdentifier: snap.pid))
        try AX.perform(el, action: action)
        note("\(action)：\(AX.describe(el))")
        return "已对 [\(id)] \(AX.describe(el)) 执行 \(action)"
    }

    public func axSetValue(id: String, value: String) throws -> String {
        guard let snap = snapshot, let el = snap.element(id) else {
            throw CUError.notFound("元素 \(id)（请先调用 ax_tree）")
        }
        try preflight(NSRunningApplication(processIdentifier: snap.pid))
        try AX.setValue(el, value)
        note("设置值：\(AX.describe(el))")
        return "已把 [\(id)] \(AX.describe(el)) 的值设为“\(value.prefix(60))”"
    }

    public func openApp(_ name: String) async throws -> String {
        if EmergencyStop.shared.stopped { throw CUError.stopped }
        let a = try await Apps.open(app: name)
        if let b = a.bundleIdentifier, Approvals.blocked.contains(b) {
            throw CUError.denied("出于安全考虑，不自动操作“\(a.localizedName ?? b)”")
        }
        try await Task.sleep(nanoseconds: 400_000_000)
        return "已打开“\(a.localizedName ?? name)”（pid \(a.processIdentifier)）"
    }

    public func openURL(_ s: String) throws -> String {
        if EmergencyStop.shared.stopped { throw CUError.stopped }
        guard let u = URL(string: s), let scheme = u.scheme?.lowercased(), ["http", "https"].contains(scheme) else {
            throw CUError.invalid("只允许打开 http/https 链接")
        }
        guard Apps.open(url: u) else { throw CUError.failed("无法打开 \(s)") }
        return "已在默认浏览器中打开 \(s)"
    }
}
