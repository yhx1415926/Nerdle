import AppKit
import CoreGraphics
import Foundation

/// 运行中的 App、窗口列表、激活与打开。
public enum Apps {
    public static func running() -> [AppInfo] {
        NSWorkspace.shared.runningApplications
            .filter { $0.activationPolicy == .regular }
            .map {
                AppInfo(name: $0.localizedName ?? "?", bundleID: $0.bundleIdentifier, pid: $0.processIdentifier,
                        active: $0.isActive, hidden: $0.isHidden)
            }
    }

    /// 按 bundle id、名称（不区分大小写）或名称前缀查找运行中的 App。
    public static func find(_ query: String) -> NSRunningApplication? {
        let apps = NSWorkspace.shared.runningApplications
        if let pid = Int32(query), let a = NSRunningApplication(processIdentifier: pid) { return a }
        if let a = apps.first(where: { $0.bundleIdentifier == query }) { return a }
        let q = query.lowercased()
        if let a = apps.first(where: { ($0.localizedName ?? "").lowercased() == q }) { return a }
        if let a = apps.first(where: { ($0.localizedName ?? "").lowercased().hasPrefix(q) && $0.activationPolicy == .regular }) {
            return a
        }
        return apps.first(where: { ($0.executableURL?.lastPathComponent ?? "").lowercased() == q })
    }

    public static func frontmost() -> NSRunningApplication? { NSWorkspace.shared.frontmostApplication }

    public static func windows(pid: Int32? = nil, includeOffscreen: Bool = false) -> [WindowInfo] {
        let opts: CGWindowListOption = includeOffscreen ? [.optionAll] : [.optionOnScreenOnly, .excludeDesktopElements]
        guard let list = CGWindowListCopyWindowInfo(opts, kCGNullWindowID) as? [[String: Any]] else { return [] }
        var out: [WindowInfo] = []
        for w in list {
            let owner = (w[kCGWindowOwnerPID as String] as? NSNumber)?.int32Value ?? 0
            if let pid = pid, owner != pid { continue }
            guard let id = (w[kCGWindowNumber as String] as? NSNumber)?.uint32Value,
                  let bdict = w[kCGWindowBounds as String] as? NSDictionary,
                  let rect = CGRect(dictionaryRepresentation: bdict as CFDictionary)
            else { continue }
            let layer = (w[kCGWindowLayer as String] as? NSNumber)?.intValue ?? 0
            let app = w[kCGWindowOwnerName as String] as? String ?? "?"
            let title = w[kCGWindowName as String] as? String ?? ""
            out.append(WindowInfo(id: id, pid: owner, app: app, title: title, frame: rect, layer: layer))
        }
        return out
    }

    /// App 最主要的窗口（普通层级、面积最大）。
    public static func mainWindow(pid: Int32) -> WindowInfo? {
        windows(pid: pid).filter { $0.layer == 0 && $0.frame.width > 40 && $0.frame.height > 40 }
            .max(by: { $0.frame.width * $0.frame.height < $1.frame.width * $1.frame.height })
    }

    /// 屏幕某点下方最上层的普通窗口。
    public static func window(at p: CGPoint) -> WindowInfo? {
        windows().first(where: { $0.layer == 0 && $0.frame.contains(p) })
    }

    @discardableResult
    public static func activate(_ app: NSRunningApplication) -> Bool {
        if app.isHidden { app.unhide() }
        return app.activate(options: [.activateAllWindows])
    }

    public static func appURL(_ query: String) -> URL? {
        if let u = NSWorkspace.shared.urlForApplication(withBundleIdentifier: query) { return u }
        let fm = FileManager.default
        let name = query.hasSuffix(".app") ? query : query + ".app"
        for dir in ["/Applications", "/System/Applications", "/System/Applications/Utilities", "/Applications/Utilities",
                    NSHomeDirectory() + "/Applications"] {
            let p = dir + "/" + name
            if fm.fileExists(atPath: p) { return URL(fileURLWithPath: p) }
        }
        if query.hasPrefix("/"), fm.fileExists(atPath: query) { return URL(fileURLWithPath: query) }
        return nil
    }

    public static func open(app query: String) async throws -> NSRunningApplication {
        if let running = find(query) {
            activate(running)
            return running
        }
        guard let url = appURL(query) else { throw CUError.notFound("App “\(query)”") }
        let cfg = NSWorkspace.OpenConfiguration()
        cfg.activates = true
        return try await NSWorkspace.shared.openApplication(at: url, configuration: cfg)
    }

    public static func open(url: URL) -> Bool { NSWorkspace.shared.open(url) }
}

/// 剪贴板。
public enum Clipboard {
    public static func get() -> String? { NSPasteboard.general.string(forType: .string) }

    @discardableResult
    public static func set(_ s: String) -> Bool {
        NSPasteboard.general.clearContents()
        return NSPasteboard.general.setString(s, forType: .string)
    }
}

/// 系统权限：录屏（看屏幕）与辅助功能（点击、输入、读取无障碍树）。
public enum Permissions {
    public static var screenRecording: Bool { CGPreflightScreenCaptureAccess() }
    public static var accessibility: Bool { AXIsProcessTrusted() }

    /// 触发系统授权提示（首次会弹窗，之后需要在系统设置中手动开启）。
    public static func request() {
        _ = CGRequestScreenCaptureAccess()
        let key = kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String
        _ = AXIsProcessTrustedWithOptions([key: true] as CFDictionary)
    }

    public static func openSettings(screen: Bool) {
        let pane = screen ? "Privacy_ScreenCapture" : "Privacy_Accessibility"
        if let u = URL(string: "x-apple.systempreferences:com.apple.preference.security?\(pane)") {
            NSWorkspace.shared.open(u)
        }
    }

    public static func summary() -> String {
        "录屏权限：\(screenRecording ? "已授权" : "未授权")；辅助功能权限：\(accessibility ? "已授权" : "未授权")。" +
            ((screenRecording && accessibility) ? "" :
                "请在“系统设置 › 隐私与安全性”中为启动本程序的 App（终端、Codex、Claude 等）开启“录屏与系统录音”和“辅助功能”。")
    }
}
