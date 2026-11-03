import Carbon.HIToolbox
import CoreGraphics
import Foundation

/// 鼠标与键盘（CGEvent）。pid 不为空时把事件直接投递给该进程（后台模式，不移动用户的光标）。
public enum Input {
    static let source = CGEventSource(stateID: .hidSystemState)

    /// 当前光标位置（全局坐标，左上角为原点）。
    public static var mouseLocation: CGPoint { CGEvent(source: nil)?.location ?? .zero }

    static func post(_ e: CGEvent, pid: Int32?) {
        if let pid = pid { e.postToPid(pid) } else { e.post(tap: .cghidEventTap) }
    }

    static func pause(_ ms: Int) { usleep(useconds_t(ms * 1000)) }

    public static func move(to p: CGPoint, pid: Int32? = nil) {
        if let e = CGEvent(mouseEventSource: source, mouseType: .mouseMoved, mouseCursorPosition: p, mouseButton: .left) {
            post(e, pid: pid)
        }
    }

    public static func click(at p: CGPoint, button: MouseButton = .left, count: Int = 1, pid: Int32? = nil) {
        let (down, up, cg): (CGEventType, CGEventType, CGMouseButton) = {
            switch button {
            case .left: return (.leftMouseDown, .leftMouseUp, .left)
            case .right: return (.rightMouseDown, .rightMouseUp, .right)
            case .middle: return (.otherMouseDown, .otherMouseUp, .center)
            }
        }()
        move(to: p, pid: pid)
        pause(30)
        for i in 1...max(1, count) {
            if let d = CGEvent(mouseEventSource: source, mouseType: down, mouseCursorPosition: p, mouseButton: cg) {
                d.setIntegerValueField(.mouseEventClickState, value: Int64(i))
                post(d, pid: pid)
            }
            pause(20)
            if let u = CGEvent(mouseEventSource: source, mouseType: up, mouseCursorPosition: p, mouseButton: cg) {
                u.setIntegerValueField(.mouseEventClickState, value: Int64(i))
                post(u, pid: pid)
            }
            pause(40)
        }
    }

    public static func drag(from a: CGPoint, to b: CGPoint, steps: Int = 24) {
        move(to: a)
        pause(30)
        if let d = CGEvent(mouseEventSource: source, mouseType: .leftMouseDown, mouseCursorPosition: a, mouseButton: .left) {
            post(d, pid: nil)
        }
        let n = max(2, steps)
        for i in 1...n {
            let t = CGFloat(i) / CGFloat(n)
            let p = CGPoint(x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t)
            if let e = CGEvent(mouseEventSource: source, mouseType: .leftMouseDragged, mouseCursorPosition: p,
                               mouseButton: .left) {
                post(e, pid: nil)
            }
            pause(12)
        }
        if let u = CGEvent(mouseEventSource: source, mouseType: .leftMouseUp, mouseCursorPosition: b, mouseButton: .left) {
            post(u, pid: nil)
        }
    }

    /// 滚动（像素）。dy > 0 向上滚，dy < 0 向下滚。
    public static func scroll(dx: Int32, dy: Int32, at p: CGPoint? = nil, pid: Int32? = nil) {
        if let p = p {
            move(to: p, pid: pid)
            pause(20)
        }
        if let e = CGEvent(scrollWheelEvent2Source: source, units: .pixel, wheelCount: 2, wheel1: dy, wheel2: dx, wheel3: 0) {
            post(e, pid: pid)
        }
    }

    // MARK: 键盘

    static let named: [String: Int] = [
        "return": kVK_Return, "enter": kVK_Return, "tab": kVK_Tab, "space": kVK_Space, "delete": kVK_Delete,
        "backspace": kVK_Delete, "forwarddelete": kVK_ForwardDelete, "del": kVK_ForwardDelete, "escape": kVK_Escape,
        "esc": kVK_Escape, "left": kVK_LeftArrow, "right": kVK_RightArrow, "up": kVK_UpArrow, "down": kVK_DownArrow,
        "home": kVK_Home, "end": kVK_End, "pageup": kVK_PageUp, "pagedown": kVK_PageDown,
        "f1": kVK_F1, "f2": kVK_F2, "f3": kVK_F3, "f4": kVK_F4, "f5": kVK_F5, "f6": kVK_F6, "f7": kVK_F7,
        "f8": kVK_F8, "f9": kVK_F9, "f10": kVK_F10, "f11": kVK_F11, "f12": kVK_F12,
    ]

    static let chars: [Character: Int] = [
        "a": kVK_ANSI_A, "b": kVK_ANSI_B, "c": kVK_ANSI_C, "d": kVK_ANSI_D, "e": kVK_ANSI_E, "f": kVK_ANSI_F,
        "g": kVK_ANSI_G, "h": kVK_ANSI_H, "i": kVK_ANSI_I, "j": kVK_ANSI_J, "k": kVK_ANSI_K, "l": kVK_ANSI_L,
        "m": kVK_ANSI_M, "n": kVK_ANSI_N, "o": kVK_ANSI_O, "p": kVK_ANSI_P, "q": kVK_ANSI_Q, "r": kVK_ANSI_R,
        "s": kVK_ANSI_S, "t": kVK_ANSI_T, "u": kVK_ANSI_U, "v": kVK_ANSI_V, "w": kVK_ANSI_W, "x": kVK_ANSI_X,
        "y": kVK_ANSI_Y, "z": kVK_ANSI_Z, "0": kVK_ANSI_0, "1": kVK_ANSI_1, "2": kVK_ANSI_2, "3": kVK_ANSI_3,
        "4": kVK_ANSI_4, "5": kVK_ANSI_5, "6": kVK_ANSI_6, "7": kVK_ANSI_7, "8": kVK_ANSI_8, "9": kVK_ANSI_9,
        "-": kVK_ANSI_Minus, "=": kVK_ANSI_Equal, "[": kVK_ANSI_LeftBracket, "]": kVK_ANSI_RightBracket,
        "\\": kVK_ANSI_Backslash, ";": kVK_ANSI_Semicolon, "'": kVK_ANSI_Quote, ",": kVK_ANSI_Comma,
        ".": kVK_ANSI_Period, "/": kVK_ANSI_Slash, "`": kVK_ANSI_Grave,
    ]

    /// 解析组合键，如 "cmd+shift+t"、"ctrl+a"、"return"、"cmd+="。
    public static func parseCombo(_ combo: String) throws -> (CGKeyCode, CGEventFlags) {
        var parts = combo.lowercased().split(separator: "+", omittingEmptySubsequences: false).map(String.init)
        // "cmd++" 之类：末尾的空串表示加号键本身
        if combo.hasSuffix("++") {
            parts = Array(parts.dropLast(2)) + ["="]
        }
        guard let keyName = parts.last, !keyName.isEmpty else { throw CUError.invalid("组合键“\(combo)”") }
        var flags: CGEventFlags = []
        for m in parts.dropLast() {
            switch m {
            case "cmd", "command", "meta", "super": flags.insert(.maskCommand)
            case "shift": flags.insert(.maskShift)
            case "alt", "option", "opt": flags.insert(.maskAlternate)
            case "ctrl", "control": flags.insert(.maskControl)
            case "fn": flags.insert(.maskSecondaryFn)
            default: throw CUError.invalid("未知修饰键“\(m)”")
            }
        }
        if let k = named[keyName] { return (CGKeyCode(k), flags) }
        if keyName.count == 1, let c = keyName.first, let k = chars[c] { return (CGKeyCode(k), flags) }
        throw CUError.invalid("未知按键“\(keyName)”")
    }

    public static func key(_ combo: String, pid: Int32? = nil) throws {
        let (code, flags) = try parseCombo(combo)
        guard let d = CGEvent(keyboardEventSource: source, virtualKey: code, keyDown: true),
              let u = CGEvent(keyboardEventSource: source, virtualKey: code, keyDown: false)
        else { throw CUError.failed("无法创建按键事件") }
        d.flags = flags
        u.flags = flags
        post(d, pid: pid)
        pause(15)
        post(u, pid: pid)
        pause(25)
    }

    /// 输入任意 Unicode 文本（中文也可以）；换行按回车键处理。
    public static func type(_ text: String, pid: Int32? = nil, delayMs: Int = 8) {
        for ch in text {
            if ch == "\n" || ch == "\r" {
                try? key("return", pid: pid)
                continue
            }
            if ch == "\t" {
                try? key("tab", pid: pid)
                continue
            }
            let units = Array(String(ch).utf16)
            guard let d = CGEvent(keyboardEventSource: source, virtualKey: 0, keyDown: true),
                  let u = CGEvent(keyboardEventSource: source, virtualKey: 0, keyDown: false)
            else { continue }
            units.withUnsafeBufferPointer { p in
                d.keyboardSetUnicodeString(stringLength: p.count, unicodeString: p.baseAddress)
                u.keyboardSetUnicodeString(stringLength: p.count, unicodeString: p.baseAddress)
            }
            post(d, pid: pid)
            post(u, pid: pid)
            pause(delayMs)
        }
    }
}
