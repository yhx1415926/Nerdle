// cu-testbench：Computer Use 端到端测试用的窗口。
// 包含按钮、文本框、可点击变色的色块和滚动列表；收到的操作实时写入 JSON（--log 路径），
// 供 `cu selftest --e2e` 断言“点到了、输对了、滚动了、截到了”。
import AppKit

final class State {
    let path: String
    var clicks = 0
    var text = ""
    var color = "green"
    var scroll: Double = 0
    var colorClicks = 0

    init(path: String) { self.path = path }

    func save() {
        let obj: [String: Any] = ["clicks": clicks, "text": text, "color": color, "scroll": scroll,
                                  "color_clicks": colorClicks, "pid": Int(ProcessInfo.processInfo.processIdentifier)]
        if let data = try? JSONSerialization.data(withJSONObject: obj, options: [.sortedKeys]) {
            try? data.write(to: URL(fileURLWithPath: path))
        }
    }
}

final class ColorBox: NSView {
    var onClick: (() -> Void)?
    var isGreen = true {
        didSet { needsDisplay = true }
    }

    override func draw(_ dirtyRect: NSRect) {
        (isGreen ? NSColor(calibratedRed: 0.224, green: 0.533, blue: 0.455, alpha: 1)
            : NSColor(calibratedRed: 0.510, green: 0.016, blue: 0.345, alpha: 1)).setFill()
        bounds.fill()
    }

    override func mouseDown(with event: NSEvent) { onClick?() }
    override func isAccessibilityElement() -> Bool { true }
    override func accessibilityRole() -> NSAccessibility.Role? { .button }
    override func accessibilityLabel() -> String? { "色块" }
    override func accessibilityPerformPress() -> Bool {
        onClick?()
        return true
    }
}

@MainActor
final class Delegate: NSObject, NSApplicationDelegate, NSTextFieldDelegate {
    var window: NSWindow!
    let state: State
    let countLabel = NSTextField(labelWithString: "还没有点击")
    let field = NSTextField(string: "")
    let box = ColorBox(frame: NSRect(x: 0, y: 0, width: 120, height: 120))
    var scrollView: NSScrollView!

    init(state: State) { self.state = state }

    func applicationDidFinishLaunching(_ notification: Notification) {
        window = NSWindow(contentRect: NSRect(x: 200, y: 200, width: 560, height: 460),
                          styleMask: [.titled, .closable, .miniaturizable], backing: .buffered, defer: false)
        window.title = "Nerdle 测试台"
        let v = NSView(frame: window.contentLayoutRect)

        let title = NSTextField(labelWithString: "Nerdle 测试台")
        title.font = NSFont.boldSystemFont(ofSize: 26)
        title.frame = NSRect(x: 24, y: 396, width: 400, height: 36)
        v.addSubview(title)

        let button = NSButton(title: "点我", target: self, action: #selector(clicked))
        button.frame = NSRect(x: 24, y: 340, width: 120, height: 32)
        v.addSubview(button)
        countLabel.frame = NSRect(x: 160, y: 346, width: 200, height: 20)
        v.addSubview(countLabel)

        field.placeholderString = "在这里输入"
        field.frame = NSRect(x: 24, y: 290, width: 320, height: 26)
        field.delegate = self
        v.addSubview(field)

        box.frame = NSRect(x: 24, y: 140, width: 120, height: 120)
        box.onClick = { [weak self] in self?.toggleColor() }
        v.addSubview(box)

        let doc = NSView(frame: NSRect(x: 0, y: 0, width: 300, height: 1500))
        for i in 0..<50 {
            let l = NSTextField(labelWithString: "第 \(i + 1) 行")
            l.frame = NSRect(x: 8, y: 1500 - CGFloat(i + 1) * 30, width: 200, height: 22)
            doc.addSubview(l)
        }
        scrollView = NSScrollView(frame: NSRect(x: 220, y: 24, width: 300, height: 236))
        scrollView.hasVerticalScroller = true
        scrollView.documentView = doc
        scrollView.contentView.postsBoundsChangedNotifications = true
        NotificationCenter.default.addObserver(self, selector: #selector(scrolled), name: NSView.boundsDidChangeNotification,
                                               object: scrollView.contentView)
        doc.scroll(NSPoint(x: 0, y: 1500))
        v.addSubview(scrollView)

        window.contentView = v
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        state.save()
    }

    @objc func clicked() {
        state.clicks += 1
        countLabel.stringValue = "已点击 \(state.clicks) 次"
        state.save()
    }

    func controlTextDidChange(_ obj: Notification) {
        state.text = field.stringValue
        state.save()
    }

    func toggleColor() {
        box.isGreen.toggle()
        state.color = box.isGreen ? "green" : "purple"
        state.colorClicks += 1
        state.save()
    }

    @objc func scrolled() {
        state.scroll = Double(scrollView.contentView.bounds.origin.y)
        state.save()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

MainActor.assumeIsolated {
    var logPath = NSTemporaryDirectory() + "cu-testbench.json"
    let args = CommandLine.arguments
    if let i = args.firstIndex(of: "--log"), i + 1 < args.count { logPath = args[i + 1] }
    let app = NSApplication.shared
    app.setActivationPolicy(.regular)
    let delegate = Delegate(state: State(path: logPath))
    app.delegate = delegate
    app.run()
    _ = delegate
}
