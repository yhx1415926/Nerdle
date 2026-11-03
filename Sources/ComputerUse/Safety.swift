import AppKit
import Carbon.HIToolbox
import Foundation

/// 按 App 授权：首次操作某个 App 时询问“仅本次 / 始终允许 / 拒绝”。终端类 App 与本程序自身一律拒绝。
public final class Approvals {
    public enum Decision: String, Codable {
        case always, deny
    }

    public static let shared = Approvals()

    /// 不允许自动操作的 App：终端（避免 AI 在终端里执行命令）与本工具自身。
    public static let blocked: Set<String> = [
        "com.apple.Terminal", "com.googlecode.iterm2", "com.mitchellh.ghostty", "dev.warp.Warp-Stable",
        "net.kovidgoyal.kitty", "io.alacritty", "org.alacritty", "com.github.wez.wezterm", "co.zeit.hyper",
        "com.apple.systempreferences", "com.apple.SecurityAgent", "com.apple.keychainaccess",
    ]

    private var session: Set<String> = []
    private var stored: [String: Decision] = [:]
    /// 非交互环境（如单元测试）下的默认处理：nil 表示弹窗询问。
    public var nonInteractiveDefault: Decision?

    public static var storeURL: URL {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first!
        return base.appendingPathComponent("NerdleCU/approvals.json")
    }

    init() { load() }

    func load() {
        guard let data = try? Data(contentsOf: Self.storeURL),
              let m = try? JSONDecoder().decode([String: Decision].self, from: data)
        else { return }
        stored = m
    }

    func save() {
        let url = Self.storeURL
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        if let data = try? JSONEncoder().encode(stored) { try? data.write(to: url) }
    }

    public func list() -> [String: String] { stored.mapValues { $0.rawValue } }

    public func revoke(_ bundleID: String) {
        stored.removeValue(forKey: bundleID)
        session.remove(bundleID)
        save()
    }

    static func key(_ app: NSRunningApplication) -> String {
        app.bundleIdentifier ?? app.executableURL?.path ?? "pid:\(app.processIdentifier)"
    }

    /// 检查是否允许操作 app；需要时在主线程弹窗询问。
    @MainActor
    public func check(_ app: NSRunningApplication) throws {
        let k = Self.key(app)
        let name = app.localizedName ?? k
        if app.processIdentifier == ProcessInfo.processInfo.processIdentifier {
            throw CUError.denied("不能操作本工具自身")
        }
        if let b = app.bundleIdentifier, Self.blocked.contains(b) {
            throw CUError.denied("出于安全考虑，不自动操作“\(name)”（终端、系统设置、钥匙串等）。请先切换到目标 App。")
        }
        if session.contains(k) || stored[k] == .always { return }
        if stored[k] == .deny { throw CUError.denied("“\(name)”在授权列表中被设为拒绝") }
        if let d = nonInteractiveDefault {
            if d == .deny { throw CUError.denied("“\(name)”未授权") }
            session.insert(k)
            return
        }
        NSApp.activate(ignoringOtherApps: true)
        let alert = NSAlert()
        alert.messageText = "允许自动操作“\(name)”吗？"
        alert.informativeText = "Computer Use 将能看到它的窗口并在其中点击和输入。随时按 ⌃⌥⌘. 急停。"
        alert.addButton(withTitle: "仅本次允许")
        alert.addButton(withTitle: "始终允许")
        alert.addButton(withTitle: "拒绝")
        switch alert.runModal() {
        case .alertFirstButtonReturn:
            session.insert(k)
        case .alertSecondButtonReturn:
            stored[k] = .always
            save()
        default:
            throw CUError.denied("用户拒绝操作“\(name)”")
        }
    }
}

/// 急停：全局快捷键 ⌃⌥⌘.（需要辅助功能权限）。触发后所有操作都会报错，直到 resume。
public final class EmergencyStop {
    public static let shared = EmergencyStop()
    public private(set) var stopped = false
    private var global: Any?
    private var local: Any?
    public var onTrigger: (() -> Void)?

    public func install() {
        guard global == nil else { return }
        let handler: (NSEvent) -> Void = { [weak self] e in
            let need: NSEvent.ModifierFlags = [.control, .option, .command]
            if e.modifierFlags.intersection(.deviceIndependentFlagsMask).isSuperset(of: need),
               e.keyCode == UInt16(kVK_ANSI_Period) {
                self?.trigger()
            }
        }
        global = NSEvent.addGlobalMonitorForEvents(matching: .keyDown, handler: handler)
        local = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { e in
            handler(e)
            return e
        }
    }

    public func trigger() {
        stopped = true
        onTrigger?()
    }

    public func resume() { stopped = false }
}
