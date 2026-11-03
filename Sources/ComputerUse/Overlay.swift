import AppKit
import Foundation

/// 悬浮指示层：屏幕顶部显示“正在自动操作”的状态条，并在最近一次操作的位置画一个代理光标圈。
/// 鼠标事件穿透，不影响用户操作。需要主线程与运行中的 NSApplication。
@MainActor
public final class Overlay {
    public static let shared = Overlay()

    private var bar: NSPanel?
    private var label: NSTextField?
    private var ring: NSPanel?
    private var hideTimer: Timer?
    public var enabled = true

    private func makePanel(_ rect: NSRect) -> NSPanel {
        let p = NSPanel(contentRect: rect, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        p.isOpaque = false
        p.backgroundColor = .clear
        p.level = .statusBar
        p.ignoresMouseEvents = true
        p.hasShadow = false
        p.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        return p
    }

    private func ensure() {
        guard bar == nil, let screen = NSScreen.main else { return }
        let w: CGFloat = 520, h: CGFloat = 30
        let f = screen.frame
        let b = makePanel(NSRect(x: f.midX - w / 2, y: f.maxY - h - 34, width: w, height: h))
        let v = NSView(frame: NSRect(x: 0, y: 0, width: w, height: h))
        v.wantsLayer = true
        v.layer?.backgroundColor = NSColor(calibratedRed: 0.51, green: 0.02, blue: 0.35, alpha: 0.88).cgColor
        v.layer?.cornerRadius = h / 2
        let t = NSTextField(labelWithString: "")
        t.frame = NSRect(x: 14, y: 6, width: w - 28, height: 18)
        t.alignment = .center
        t.textColor = .white
        t.font = NSFont.systemFont(ofSize: 13, weight: .medium)
        v.addSubview(t)
        b.contentView = v
        bar = b
        label = t

        let r = makePanel(NSRect(x: 0, y: 0, width: 28, height: 28))
        let rv = NSView(frame: NSRect(x: 0, y: 0, width: 28, height: 28))
        rv.wantsLayer = true
        rv.layer?.borderColor = NSColor(calibratedRed: 0.22, green: 0.53, blue: 0.45, alpha: 0.95).cgColor
        rv.layer?.borderWidth = 3
        rv.layer?.cornerRadius = 14
        r.contentView = rv
        ring = r
    }

    /// point 为全局 CG 坐标（左上角原点）。
    public func show(_ status: String, at point: CGPoint? = nil) {
        guard enabled else { return }
        ensure()
        label?.stringValue = status + "    ⌃⌥⌘. 急停"
        bar?.orderFrontRegardless()
        if let p = point, let ring = ring {
            let primaryHeight = NSScreen.screens.first?.frame.height ?? 0
            ring.setFrameOrigin(NSPoint(x: p.x - 14, y: primaryHeight - p.y - 14))
            ring.orderFrontRegardless()
        }
        hideTimer?.invalidate()
        hideTimer = Timer.scheduledTimer(withTimeInterval: 4, repeats: false) { [weak self] _ in
            Task { @MainActor in self?.hide() }
        }
    }

    public func hide() {
        bar?.orderOut(nil)
        ring?.orderOut(nil)
    }
}
