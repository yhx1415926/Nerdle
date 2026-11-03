import ApplicationServices
import CoreGraphics
import Foundation

/// 无障碍树中的一个节点（快照）。id 在同一次快照内有效，用于后续 ax_action / ax_set_value。
public struct AXNode: Codable {
    public let id: String
    public let role: String
    public let subrole: String?
    public let title: String?
    public let value: String?
    public let label: String?
    public let frame: CGRect?
    public let actions: [String]
    public let enabled: Bool?
    public let focused: Bool?
    public var children: [AXNode]
}

public final class AXSnapshot {
    public let pid: Int32
    public let root: AXNode
    public let count: Int
    public let truncated: Bool
    var elements: [String: AXUIElement]

    init(pid: Int32, root: AXNode, elements: [String: AXUIElement], truncated: Bool) {
        self.pid = pid
        self.root = root
        self.elements = elements
        self.count = elements.count
        self.truncated = truncated
    }

    public func element(_ id: String) -> AXUIElement? { elements[id] }
}

public enum AX {
    static func attr(_ el: AXUIElement, _ name: String) -> CFTypeRef? {
        var v: CFTypeRef?
        let err = AXUIElementCopyAttributeValue(el, name as CFString, &v)
        return err == .success ? v : nil
    }

    static func string(_ el: AXUIElement, _ name: String) -> String? {
        guard let v = attr(el, name) else { return nil }
        if let s = v as? String { return s.isEmpty ? nil : String(s.prefix(300)) }
        if let n = v as? NSNumber { return n.stringValue }
        if CFGetTypeID(v) == AXValueGetTypeID() { return nil }
        return nil
    }

    static func bool(_ el: AXUIElement, _ name: String) -> Bool? {
        (attr(el, name) as? NSNumber)?.boolValue
    }

    static func frame(_ el: AXUIElement) -> CGRect? {
        guard let pv = attr(el, kAXPositionAttribute as String), let sv = attr(el, kAXSizeAttribute as String),
              CFGetTypeID(pv) == AXValueGetTypeID(), CFGetTypeID(sv) == AXValueGetTypeID()
        else { return nil }
        var p = CGPoint.zero, s = CGSize.zero
        // swiftlint:disable:next force_cast
        AXValueGetValue(pv as! AXValue, .cgPoint, &p)
        // swiftlint:disable:next force_cast
        AXValueGetValue(sv as! AXValue, .cgSize, &s)
        return CGRect(origin: p, size: s)
    }

    static func actions(_ el: AXUIElement) -> [String] {
        var names: CFArray?
        guard AXUIElementCopyActionNames(el, &names) == .success, let arr = names as? [String] else { return [] }
        return arr
    }

    static func children(_ el: AXUIElement) -> [AXUIElement] {
        (attr(el, kAXChildrenAttribute as String) as? [AXUIElement]) ?? []
    }

    /// 生成 App 的无障碍树快照。默认从各窗口开始；includeMenuBar 时加入菜单栏。
    public static func snapshot(pid: Int32, maxDepth: Int = 8, maxNodes: Int = 600, includeMenuBar: Bool = false,
                                focusedWindowOnly: Bool = false) throws -> AXSnapshot {
        guard Permissions.accessibility else { throw CUError.permission("辅助功能") }
        let app = AXUIElementCreateApplication(pid)
        var roots: [AXUIElement] = []
        if focusedWindowOnly, let w = attr(app, kAXFocusedWindowAttribute as String) {
            // swiftlint:disable:next force_cast
            roots.append(w as! AXUIElement)
        } else {
            roots += (attr(app, kAXWindowsAttribute as String) as? [AXUIElement]) ?? []
        }
        if includeMenuBar, let mb = attr(app, kAXMenuBarAttribute as String) {
            // swiftlint:disable:next force_cast
            roots.append(mb as! AXUIElement)
        }
        var elements: [String: AXUIElement] = [:]
        var truncated = false

        func build(_ el: AXUIElement, id: String, depth: Int) -> AXNode {
            elements[id] = el
            var kids: [AXNode] = []
            if depth < maxDepth {
                for (i, c) in children(el).enumerated() {
                    if elements.count >= maxNodes {
                        truncated = true
                        break
                    }
                    kids.append(build(c, id: "\(id).\(i)", depth: depth + 1))
                }
            } else if !children(el).isEmpty {
                truncated = true
            }
            return AXNode(id: id, role: string(el, kAXRoleAttribute as String) ?? "?",
                          subrole: string(el, kAXSubroleAttribute as String),
                          title: string(el, kAXTitleAttribute as String),
                          value: string(el, kAXValueAttribute as String),
                          label: string(el, kAXDescriptionAttribute as String) ?? string(el, kAXHelpAttribute as String),
                          frame: frame(el), actions: actions(el), enabled: bool(el, kAXEnabledAttribute as String),
                          focused: bool(el, kAXFocusedAttribute as String), children: kids)
        }

        var rootKids: [AXNode] = []
        for (i, r) in roots.enumerated() {
            if elements.count >= maxNodes {
                truncated = true
                break
            }
            rootKids.append(build(r, id: "\(i)", depth: 0))
        }
        let root = AXNode(id: "app", role: "AXApplication", subrole: nil,
                          title: string(app, kAXTitleAttribute as String), value: nil, label: nil, frame: nil,
                          actions: [], enabled: nil, focused: nil, children: rootKids)
        return AXSnapshot(pid: pid, root: root, elements: elements, truncated: truncated)
    }

    /// 缩进文本形式，适合给语言模型阅读：[id] 角色 "标题" 值=… 说明=… @(x,y,w,h) 动作…
    public static func render(_ node: AXNode, depth: Int = 0, filter: String? = nil, into out: inout [String]) {
        let f = filter?.lowercased()
        let text = [node.title, node.value, node.label].compactMap { $0 }.joined(separator: " ")
        let match = f == nil || text.lowercased().contains(f!) || node.role.lowercased().contains(f!)
        if match && node.id != "app" {
            var s = String(repeating: "  ", count: max(0, depth - 1)) + "[\(node.id)] \(node.role)"
            if let sr = node.subrole { s += "/\(sr)" }
            if let t = node.title { s += " “\(t)”" }
            if let v = node.value { s += " 值=“\(v.prefix(80))”" }
            if let l = node.label { s += " 说明=“\(l.prefix(80))”" }
            if let r = node.frame {
                s += String(format: " @(%.0f,%.0f,%.0f,%.0f)", r.origin.x, r.origin.y, r.width, r.height)
            }
            let acts = node.actions.filter { $0 != "AXShowMenu" && $0 != "AXScrollToVisible" }
            if !acts.isEmpty { s += " 动作=" + acts.joined(separator: ",") }
            if node.enabled == false { s += " 已禁用" }
            if node.focused == true { s += " 焦点" }
            out.append(s)
        }
        for c in node.children { render(c, depth: depth + 1, filter: filter, into: &out) }
    }

    public static func perform(_ el: AXUIElement, action: String) throws {
        let err = AXUIElementPerformAction(el, action as CFString)
        guard err == .success else { throw CUError.failed("动作 \(action)（AX 错误 \(err.rawValue)）") }
    }

    public static func setValue(_ el: AXUIElement, _ v: String) throws {
        let err = AXUIElementSetAttributeValue(el, kAXValueAttribute as CFString, v as CFTypeRef)
        guard err == .success else { throw CUError.failed("设置值（AX 错误 \(err.rawValue)）") }
    }

    public static func focus(_ el: AXUIElement) throws {
        let err = AXUIElementSetAttributeValue(el, kAXFocusedAttribute as CFString, kCFBooleanTrue)
        guard err == .success else { throw CUError.failed("设置焦点（AX 错误 \(err.rawValue)）") }
    }

    /// 屏幕某点下的无障碍元素（后台点击用：命中测试后执行 AXPress，不移动光标）。
    public static func element(at p: CGPoint) -> AXUIElement? {
        var el: AXUIElement?
        let err = AXUIElementCopyElementAtPosition(AXUIElementCreateSystemWide(), Float(p.x), Float(p.y), &el)
        return err == .success ? el : nil
    }

    public static func pid(of el: AXUIElement) -> Int32? {
        var pid: pid_t = 0
        return AXUIElementGetPid(el, &pid) == .success ? pid : nil
    }

    public static func describe(_ el: AXUIElement) -> String {
        let role = string(el, kAXRoleAttribute as String) ?? "?"
        let t = string(el, kAXTitleAttribute as String) ?? string(el, kAXDescriptionAttribute as String) ?? ""
        return t.isEmpty ? role : "\(role) “\(t)”"
    }

    /// 沿父链向上找第一个支持 action 的元素（命中测试常落在静态文本上）。
    public static func ancestor(_ el: AXUIElement, supporting action: String, maxUp: Int = 4) -> AXUIElement? {
        var cur: AXUIElement? = el
        for _ in 0...maxUp {
            guard let c = cur else { return nil }
            if actions(c).contains(action) { return c }
            if let p = attr(c, kAXParentAttribute as String) {
                // swiftlint:disable:next force_cast
                cur = (p as! AXUIElement)
            } else {
                cur = nil
            }
        }
        return nil
    }
}
