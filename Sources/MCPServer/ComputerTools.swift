import AppKit
import ComputerUse
import Foundation

/// Computer Use 工具集（对应 Codex Computer Use 的能力：看屏幕、读无障碍树、点击、输入、菜单、剪贴板）。
@MainActor
final class ComputerTools {
    let session: Session
    init(session: Session) { self.session = session }

    static let spaceProp = prop("string", "坐标空间：screenshot＝最近一次截图的像素（默认），screen＝屏幕点",
                                enumValues: ["screenshot", "screen"], def: "screenshot")

    func space(_ a: Args) throws -> CoordSpace {
        guard let s = a.string("space") else { return .screenshot }
        guard let v = CoordSpace(rawValue: s) else { throw ToolError("space 只能是 screenshot 或 screen") }
        return v
    }

    func point(_ a: Args, _ kx: String = "x", _ ky: String = "y") throws -> CGPoint {
        try session.resolve(x: a.needDouble(kx), y: a.needDouble(ky), space: space(a))
    }

    func shotContent(_ shot: Shot, _ note: String = "") -> [Content] {
        let desc = String(format: "截图 %d×%d（%@）。坐标原点在左上角；点击时直接使用这张图的像素坐标（space=screenshot）。",
                          shot.width, shot.height, shot.source)
        return [.image(shot.png()), .text(note.isEmpty ? desc : note + "\n" + desc)]
    }

    /// 动作后可选附带一张新截图，减少一次往返。
    func after(_ a: Args, _ text: String) async throws -> [Content] {
        guard a.bool("screenshot_after") == true else { return [.text(text)] }
        try await Task.sleep(nanoseconds: 350_000_000)
        let shot = try await session.screenshot(maxWidth: a.int("max_width") ?? 1280)
        return shotContent(shot, text)
    }

    var tools: [Tool] {
        let after = prop("boolean", "动作完成后附带一张新的整屏截图", def: false)
        return [
            Tool(name: "screenshot", title: "截图",
                 description: "截取整个屏幕、某个 App 的主窗口或指定窗口（窗口被遮挡也能截到）。返回 PNG 图片。",
                 properties: ["app": prop("string", "App 名称、bundle id 或 pid；省略则截整个屏幕"),
                              "window_id": prop("integer", "窗口 id（来自 list_windows）"),
                              "display": prop("integer", "显示器序号，0 为主显示器", def: 0),
                              "max_width": prop("integer", "图片最大宽度（像素），越小越省 token", def: 1280)],
                 required: [], readOnly: true) { a in
                let shot = try await self.session.screenshot(app: a.string("app"), window: a.int("window_id").map { UInt32($0) },
                                                             display: a.int("display"), maxWidth: a.int("max_width") ?? 1280)
                return self.shotContent(shot)
            },
            Tool(name: "zoom", title: "放大局部",
                 description: "以全分辨率重新截取最近一次截图的来源，并裁出其中一个矩形区域（截图像素坐标），用于看清小字或小图标。",
                 properties: ["x": prop("number", "左上角 x"), "y": prop("number", "左上角 y"),
                              "width": prop("number", "宽度"), "height": prop("number", "高度")],
                 required: ["x", "y", "width", "height"], readOnly: true) { a in
                let img = try await self.session.zoom(CGRect(x: a.needDouble("x"), y: a.needDouble("y"),
                                                             width: a.needDouble("width"), height: a.needDouble("height")))
                return [.image(ImageCodec.png(img)), .text("放大区域 \(img.width)×\(img.height) 像素（仅供查看，坐标仍以原截图为准）")]
            },
            Tool(name: "ocr", title: "识别文字",
                 description: "对最近一次截图的来源做文字识别（中英文），返回每段文字及其在该截图中的像素位置，可直接用于 click。",
                 properties: ["app": prop("string", "先截取该 App 的窗口再识别；省略则用最近一次截图")],
                 required: [], readOnly: true) { a in
                let boxes = try await self.session.ocr(app: a.string("app"))
                if boxes.isEmpty { return [.text("没有识别到文字")] }
                let lines = boxes.map {
                    String(format: "“%@” 中心(%.0f, %.0f) 框(%.0f,%.0f,%.0f,%.0f)", $0.text, $0.rect.midX, $0.rect.midY,
                           $0.rect.minX, $0.rect.minY, $0.rect.width, $0.rect.height)
                }
                return [.text("识别到 \(boxes.count) 段文字（截图像素坐标）：\n" + lines.joined(separator: "\n"))]
            },
            Tool(name: "list_apps", title: "列出 App", description: "列出运行中的 App（名称、bundle id、pid、是否前台）。",
                 properties: [:], required: [], readOnly: true) { _ in
                let lines = Apps.running().map { "\($0.active ? "▶" : " ") \($0.name)  \($0.bundleID ?? "")  pid \($0.pid)" }
                return [.text(lines.joined(separator: "\n"))]
            },
            Tool(name: "list_windows", title: "列出窗口",
                 description: "列出屏幕上的普通窗口：id、所属 App、标题、屏幕坐标（点）。",
                 properties: ["app": prop("string", "只列出该 App 的窗口")], required: [], readOnly: true) { a in
                var pid: Int32?
                if let name = a.string("app") {
                    guard let app = Apps.find(name) else { throw CUError.notFound(name) }
                    pid = app.processIdentifier
                }
                let lines = Apps.windows(pid: pid).filter { $0.layer == 0 }.map {
                    String(format: "%u  %@  “%@”  屏幕坐标(%.0f,%.0f,%.0f,%.0f)", $0.id, $0.app, $0.title, $0.frame.minX,
                           $0.frame.minY, $0.frame.width, $0.frame.height)
                }
                return [.text(lines.isEmpty ? "没有窗口" : lines.joined(separator: "\n"))]
            },
            Tool(name: "ax_tree", title: "无障碍树",
                 description: "读取 App 的无障碍（Accessibility）元素树：角色、标题、值、屏幕坐标与可执行动作。比截图更精确、更省 token。元素 id 用于 ax_action / ax_set_value。",
                 properties: ["app": prop("string", "App 名称或 bundle id；省略则为前台 App"),
                              "filter": prop("string", "只显示标题、值或角色包含该文字的元素"),
                              "max_depth": prop("integer", "最大深度", def: 8),
                              "max_nodes": prop("integer", "最多元素数", def: 600),
                              "menu_bar": prop("boolean", "包含菜单栏", def: false)],
                 required: [], readOnly: true) { a in
                [.text(try self.session.axTree(app: a.string("app"), maxDepth: a.int("max_depth") ?? 8,
                                               maxNodes: a.int("max_nodes") ?? 600, filter: a.string("filter"),
                                               menuBar: a.bool("menu_bar") ?? false))]
            },
            Tool(name: "ax_action", title: "无障碍动作",
                 description: "对 ax_tree 中的元素执行动作（默认 AXPress，相当于点击；也可 AXShowMenu、AXIncrement 等）。不移动鼠标，App 在后台也能用。",
                 properties: ["id": prop("string", "元素 id，如 0.3.1"), "action": prop("string", "动作名", def: "AXPress"),
                              "screenshot_after": after],
                 required: ["id"], readOnly: false) { a in
                try await self.after(a, try self.session.axAction(id: a.need("id"), action: a.string("action") ?? "AXPress"))
            },
            Tool(name: "ax_set_value", title: "设置元素的值",
                 description: "直接设置 ax_tree 中文本框等元素的值（不经过键盘）。",
                 properties: ["id": prop("string", "元素 id"), "value": prop("string", "新的值"), "screenshot_after": after],
                 required: ["id", "value"], readOnly: false) { a in
                try await self.after(a, try self.session.axSetValue(id: a.need("id"), value: a.need("value")))
            },
            Tool(name: "click", title: "点击",
                 description: "在某点点击。background=true 时不移动光标：对该位置的无障碍元素执行 AXPress（适合按钮，App 可在后台）。",
                 properties: ["x": prop("number", "x"), "y": prop("number", "y"), "space": Self.spaceProp,
                              "button": prop("string", "按键", enumValues: ["left", "right", "middle"], def: "left"),
                              "count": prop("integer", "点击次数（2 为双击）", def: 1),
                              "background": prop("boolean", "后台点击（命中测试 + AXPress）", def: false),
                              "screenshot_after": after],
                 required: ["x", "y"], readOnly: false) { a in
                let p = try self.point(a)
                let b = MouseButton(rawValue: a.string("button") ?? "left") ?? .left
                return try await self.after(a, try self.session.click(p, button: b, count: a.int("count") ?? 1,
                                                                      background: a.bool("background") ?? false))
            },
            Tool(name: "double_click", title: "双击", description: "在某点双击。",
                 properties: ["x": prop("number", "x"), "y": prop("number", "y"), "space": Self.spaceProp, "screenshot_after": after],
                 required: ["x", "y"], readOnly: false) { a in
                try await self.after(a, try self.session.click(try self.point(a), count: 2))
            },
            Tool(name: "move", title: "移动光标", description: "把光标移到某点（悬停）。",
                 properties: ["x": prop("number", "x"), "y": prop("number", "y"), "space": Self.spaceProp],
                 required: ["x", "y"], readOnly: false) { a in
                [.text(try self.session.move(try self.point(a)))]
            },
            Tool(name: "drag", title: "拖拽", description: "按住左键从 (x1, y1) 拖到 (x2, y2)。",
                 properties: ["x1": prop("number", "起点 x"), "y1": prop("number", "起点 y"), "x2": prop("number", "终点 x"),
                              "y2": prop("number", "终点 y"), "space": Self.spaceProp, "screenshot_after": after],
                 required: ["x1", "y1", "x2", "y2"], readOnly: false) { a in
                try await self.after(a, try self.session.drag(try self.point(a, "x1", "y1"), try self.point(a, "x2", "y2")))
            },
            Tool(name: "scroll", title: "滚动", description: "滚动（像素）：dy 为正向上、为负向下；可指定在哪一点滚动。",
                 properties: ["dx": prop("integer", "水平滚动", def: 0), "dy": prop("integer", "垂直滚动", def: -300),
                              "x": prop("number", "在此点滚动（可选）"), "y": prop("number", "在此点滚动（可选）"),
                              "space": Self.spaceProp, "screenshot_after": after],
                 required: [], readOnly: false) { a in
                let p: CGPoint? = try (a.double("x") != nil && a.double("y") != nil ? self.point(a) : nil)
                return try await self.after(a, try self.session.scroll(dx: a.int("dx") ?? 0, dy: a.int("dy") ?? -300, at: p))
            },
            Tool(name: "type_text", title: "输入文字",
                 description: "向前台 App（或指定 App，会先激活它）输入文字，支持中文；换行等同回车。background=true 时按 pid 投递、不切换前台（部分 App 不支持）。",
                 properties: ["text": prop("string", "要输入的文字"), "app": prop("string", "目标 App（可选）"),
                              "background": prop("boolean", "后台投递", def: false), "screenshot_after": after],
                 required: ["text"], readOnly: false) { a in
                try await self.after(a, try await self.session.type(a.need("text"), app: a.string("app"),
                                                                    background: a.bool("background") ?? false))
            },
            Tool(name: "key", title: "按键",
                 description: "按下组合键，如 return、escape、tab、cmd+l、cmd+shift+t、ctrl+a、up、pagedown。",
                 properties: ["combo": prop("string", "组合键"), "app": prop("string", "目标 App（可选）"),
                              "background": prop("boolean", "后台投递", def: false), "screenshot_after": after],
                 required: ["combo"], readOnly: false) { a in
                try await self.after(a, try await self.session.key(a.need("combo"), app: a.string("app"),
                                                                   background: a.bool("background") ?? false))
            },
            Tool(name: "open_app", title: "打开 App", description: "打开或切换到某个 App（名称或 bundle id）。",
                 properties: ["name": prop("string", "App 名称或 bundle id"), "screenshot_after": after],
                 required: ["name"], readOnly: false) { a in
                try await self.after(a, try await self.session.openApp(a.need("name")))
            },
            Tool(name: "open_url", title: "打开网址", description: "在默认浏览器中打开 http/https 链接。",
                 properties: ["url": prop("string", "链接"), "screenshot_after": after],
                 required: ["url"], readOnly: false) { a in
                try await self.after(a, try self.session.openURL(a.need("url")))
            },
            Tool(name: "clipboard_get", title: "读取剪贴板", description: "读取剪贴板中的文字。",
                 properties: [:], required: [], readOnly: true) { _ in
                [.text(Clipboard.get() ?? "（剪贴板中没有文字）")]
            },
            Tool(name: "clipboard_set", title: "写入剪贴板", description: "把文字写入剪贴板（之后可用 key cmd+v 粘贴）。",
                 properties: ["text": prop("string", "文字")], required: ["text"], readOnly: false) { a in
                Clipboard.set(try a.need("text"))
                return [.text("已写入剪贴板")]
            },
            Tool(name: "wait", title: "等待", description: "等待若干秒（最多 30 秒），用于等页面加载或动画结束。",
                 properties: ["seconds": prop("number", "秒数", def: 1)], required: [], readOnly: true) { a in
                let s = min(30, max(0, a.double("seconds") ?? 1))
                try await Task.sleep(nanoseconds: UInt64(s * 1e9))
                return [.text("已等待 \(s) 秒")]
            },
            Tool(name: "permissions", title: "权限状态",
                 description: "查看录屏与辅助功能权限；request=true 时触发系统授权提示并打开设置页。",
                 properties: ["request": prop("boolean", "请求授权", def: false)], required: [], readOnly: true) { a in
                if a.bool("request") == true {
                    Permissions.request()
                    if !Permissions.screenRecording { Permissions.openSettings(screen: true) }
                    else if !Permissions.accessibility { Permissions.openSettings(screen: false) }
                }
                return [.text(Permissions.summary())]
            },
            Tool(name: "resume", title: "恢复", description: "在用户急停（⌃⌥⌘.）或接管（移动鼠标）后，经用户同意恢复自动操作。",
                 properties: [:], required: [], readOnly: false) { _ in
                self.session.resume()
                return [.text("已恢复。请先 screenshot 重新确认屏幕状态。")]
            },
        ]
    }
}
