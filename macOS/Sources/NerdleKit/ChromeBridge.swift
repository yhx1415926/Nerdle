import Foundation
import AppKit

/// The official nerdlegame.com variants the local rules can play.
public enum WebVariant: String, CaseIterable, Identifiable, Codable, Sendable {
    case classic, mini, micro
    public var id: String { rawValue }
    public var length: Int { ["classic":8,"mini":6,"micro":5][rawValue]! }
    public var title: String { ["classic":"Classic · 8 格","mini":"Mini · 6 格","micro":"Micro · 5 格"][rawValue]! }
    public var url: URL { URL(string:["classic":"https://nerdlegame.com/","mini":"https://mini.nerdlegame.com/","micro":"https://micro.nerdlegame.com/"][rawValue]!)! }
    /// Host used to find an already open tab.
    var host: String { url.host! }
}

/// What the page shows right now: committed rows with colours, plus characters typed but not yet submitted.
public struct WebBoard: Sendable, Equatable {
    public var length: Int
    public var rowCount: Int
    public var rows: [FeedbackRow]
    public var pending: String
    public var won: Bool { rows.last?.colors.allSatisfy { $0 == 2 } ?? false }
    public var over: Bool { won || rows.count >= rowCount }
    public init(length: Int, rowCount: Int, rows: [FeedbackRow], pending: String) { self.length = length; self.rowCount = rowCount; self.rows = rows; self.pending = pending }

    /// Parse the JSON produced by `ChromeBridge.stateScript`: rows of [character, state] cells.
    public static func parse(_ json: String) throws -> WebBoard {
        guard let data = json.data(using:.utf8),
              let object = try? JSONSerialization.jsonObject(with:data) as? [String:Any],
              let raw = object["rows"] as? [[[String]]], let first = raw.first, !first.isEmpty else {
            throw NerdleError("没有在页面上找到 Nerdle 棋盘。请确认标签页已加载完成。")
        }
        func symbol(_ s: String) -> String {
            switch s { case "×","x","X","multiply": "*"; case "÷","divide": "/"; case "−","minus": "-"; case "plus": "+"; default: s }
        }
        var rows: [FeedbackRow] = [], pending = ""
        for cells in raw {
            let states = cells.map { $0.count > 1 ? $0[1] : "" }
            let chars = cells.map { symbol($0.first ?? "") }
            if states.allSatisfy({ ["absent","present","correct"].contains($0) }) {
                rows.append(FeedbackRow(equation:chars.joined(), colors:states.map { ["absent":0,"present":1,"correct":2][$0]! }))
            } else {
                if pending.isEmpty { pending = chars.filter { $0.count == 1 && $0 != "" }.joined() }
                break
            }
        }
        return WebBoard(length:first.count, rowCount:raw.count, rows:rows, pending:pending)
    }
}

/// One Chrome tab addressed by ids, so scripts reach it even when it is not in front.
public struct ChromeTab: Sendable, Hashable { public let window: Int; public let tab: Int }

/// Drives Google Chrome through AppleScript `execute javascript`. Reads the board from the DOM and
/// clicks the page's own on-screen keys, one per call, so every keystroke is visible.
/// Requires Chrome › View › Developer › Allow JavaScript from Apple Events, and Automation permission.
@MainActor public final class ChromeBridge {
    public init() {}
    public static let setupHint = "请在 Chrome 菜单栏选择 显示 › 开发者 › 允许 Apple 事件中的 JavaScript；并在 系统设置 › 隐私与安全性 › 自动化 中允许 Nerdle 控制 Google Chrome。"

    static let stateScript = """
    (function(){var rows=[];for(var r=1;r<=10;r++){var row=document.getElementById('row'+r);if(!row)break;
    rows.push(Array.from(row.querySelectorAll('.keyboard-cell')).map(function(c){var a=(c.getAttribute('aria-label')||'').trim().split(/\\s+/);
    var ch=a[0]==='undefined'?'':(a[0]||'');return [ch,a[1]||''];}));}
    return JSON.stringify({rows:rows});})()
    """
    static func pressScript(_ label: String) -> String {
        """
        (function(){var bs=Array.from(document.querySelectorAll('button'));var b=bs.find(function(x){return (x.getAttribute('aria-label')||'').trim().split(/\\s+/)[0]==='\(label)';});
        if(!b)return 'missing';b.click();try{b.animate([{transform:'scale(0.86)',filter:'brightness(0.8)'},{transform:'scale(1)'}],{duration:220});}catch(e){}return 'ok';})()
        """
    }
    static let dismissScript = """
    (function(){var b=Array.from(document.querySelectorAll('button')).find(function(x){return /^(play now|play|start)$/i.test(x.textContent.trim());});if(b){b.click();return 'dismissed';}return 'none';})()
    """
    static func label(_ key: Character) -> String? {
        switch key {
        case "0"..."9": String(key)
        case "+": "+"
        case "-": "minus"
        case "*": "*"
        case "/": "/"
        case "=": "="
        default: nil
        }
    }

    private func applescript(_ source: String) throws -> String {
        var error: NSDictionary?
        guard let script = NSAppleScript(source:source) else { throw NerdleError("无法创建 AppleScript。") }
        let result = script.executeAndReturnError(&error)
        if let error {
            let number = error[NSAppleScript.errorNumber] as? Int ?? 0
            let message = error[NSAppleScript.errorMessage] as? String ?? ""
            if number == -1743 || number == -1744 || message.contains("JavaScript") || message.contains("Apple Events") { throw NerdleError(Self.setupHint) }
            if number == -600 || number == -1728 || number == -1719 { throw NerdleError("找不到演示用的 Chrome 标签页（可能已被关闭）。") }
            throw NerdleError("Chrome 控制失败：\(message)（\(number)）")
        }
        return result.stringValue ?? ""
    }
    private static func quoted(_ s: String) -> String {
        "\"" + s.replacingOccurrences(of:"\\", with:"\\\\").replacingOccurrences(of:"\"", with:"\\\"") + "\""
    }
    public static let bundleID = "com.google.Chrome"
    public static var isRunning: Bool { !NSRunningApplication.runningApplications(withBundleIdentifier:bundleID).isEmpty }
    /// The tab this bridge drives ("window id,tab id"); every script targets it, not whatever tab is in front.
    private var target: (window: Int, tab: Int)?

    /// Pages that count as "nothing open yet" and can be reused instead of adding another tab.
    static let blankPrefixes = ["chrome://newtab", "chrome://new-tab-page", "chrome-search://", "about:blank"]

    /// Show `url` in Chrome and remember the tab. Reuses a tab whose URL starts with `reuse`, else the
    /// front tab when it is a blank new-tab page, else adds a tab. Never asks AppleScript to launch Chrome:
    /// a cold start goes through Launch Services so Chrome opens its profile normally.
    /// Returns a short description of what happened.
    @discardableResult public func show(_ url: URL, reuse prefix: String? = nil) async throws -> String {
        target = nil
        guard let app = NSWorkspace.shared.urlForApplication(withBundleIdentifier:Self.bundleID) else { throw NerdleError("没有找到 Google Chrome。") }
        var how = "在新标签页打开"
        if Self.isRunning {
            let blanks = Self.blankPrefixes.map { "u starts with \(Self.quoted($0))" }.joined(separator:" or ")
            let match = prefix.map { p in """
                  repeat with w in windows
                    set i to 0
                    repeat with t in tabs of w
                      set i to i + 1
                      if (URL of t) starts with \(Self.quoted(p)) then
                        set active tab index of w to i
                        set index of w to 1
                        activate
                        return "found," & (id of w) & "," & (id of t)
                      end if
                    end repeat
                  end repeat
                """ } ?? ""
            let r = try applescript("""
            tell application "Google Chrome"
              if (count of windows) = 0 then return "nowindow"
            \(match)
              set w to front window
              set t to active tab of w
              set u to URL of t
              if \(blanks) then
                set URL of t to \(Self.quoted(url.absoluteString))
                activate
                return "reused," & (id of w) & "," & (id of t)
              end if
              tell w to set t to make new tab with properties {URL:\(Self.quoted(url.absoluteString))}
              activate
              return "new," & (id of w) & "," & (id of t)
            end tell
            """)
            let parts = r.split(separator:",").map(String.init)
            if parts.count == 3,let w = Int(parts[1]),let t = Int(parts[2]) {
                target = (w,t)
                return parts[0] == "found" ? "切换到已打开的标签页" : parts[0] == "reused" ? "在空白标签页中打开" : how
            }
            how = "在新窗口打开"
        } else { how = "启动 Chrome 并打开" }
        let config = NSWorkspace.OpenConfiguration();config.activates = true
        _ = try await NSWorkspace.shared.open([url],withApplicationAt:app,configuration:config)
        for _ in 0..<40 {                           // wait for the window to exist, then find our tab
            try await Task.sleep(nanoseconds:250_000_000)
            if Self.isRunning,let r = try? applescript("""
            tell application "Google Chrome"
              repeat with w in windows
                repeat with t in tabs of w
                  if (URL of t) starts with \(Self.quoted("https://" + (url.host ?? "") + "/")) then return (id of w) & "," & (id of t)
                end repeat
              end repeat
              return ""
            end tell
            """),case let parts = r.split(separator:",").compactMap({ Int($0) }),parts.count == 2 { target = (parts[0],parts[1]);return how }
        }
        throw NerdleError("Chrome 没有打开页面。如果 Chrome 显示了错误窗口，请先关闭它再重试。")
    }
    public func javascript(_ js: String) throws -> String {
        guard Self.isRunning else { throw NerdleError("Google Chrome 已退出。") }
        guard let target else { throw NerdleError("还没有打开 Nerdle 页面。") }
        return try applescript("""
        tell application "Google Chrome" to execute (tab id \(target.tab) of window id \(target.window)) javascript \(Self.quoted(js))
        """)
    }
    public func state() throws -> WebBoard { try WebBoard.parse(javascript(Self.stateScript)) }

    /// 是不是 nerdlegame.com 及其子域（mini、micro、pro…）的页面。
    public static func isNerdlePage(_ url: String) -> Bool {
        guard let host = URL(string:url)?.host?.lowercased() else { return false }
        return host == "nerdlegame.com" || host.hasSuffix(".nerdlegame.com")
    }
    /// 关闭 Chrome 里所有 Nerdle 网页（不需要开启 JavaScript 权限）；标签页关完的窗口随之关闭。返回关闭的标签页数。
    @discardableResult public func closeNerdlePages() throws -> Int {
        guard Self.isRunning else { return 0 }
        let listing = try applescript("""
        tell application "Google Chrome"
          set out to ""
          repeat with w in windows
            repeat with t in tabs of w
              set out to out & ((id of w) as text) & (character id 9) & ((id of t) as text) & (character id 9) & (URL of t) & (character id 10)
            end repeat
          end repeat
          return out
        end tell
        """)
        let doomed = listing.split(separator:"\n").compactMap { line -> ChromeTab? in
            let f = line.split(separator:"\t",maxSplits:2).map(String.init)
            guard f.count == 3,Self.isNerdlePage(f[2]),let w = Int(f[0]),let t = Int(f[1]) else { return nil }
            return ChromeTab(window:w,tab:t)
        }
        guard !doomed.isEmpty else { return 0 }
        _ = try applescript("""
        tell application "Google Chrome"
        \(doomed.map { "  try\n    close (tab id \($0.tab) of window id \($0.window))\n  end try" }.joined(separator:"\n"))
        end tell
        """)
        if target.map({ t in doomed.contains { $0.window == t.window && $0.tab == t.tab } }) == true { target = nil }
        return doomed.count
    }

    // MARK: 多窗口同时演示

    /// 装进页面的小工具：把棋盘缩放到窗口大小（__nbFit），关掉弹窗（__nbClose），
    /// 在页面里按固定间隔依次点键（__nbType），这样 12 个窗口可以真正同时键入，不受 AppleScript 往返的拖累。
    public static let pageHelpers = """
    window.__nbFit||(function(){
     window.__nbFit=function(){var r1=document.getElementById('row1');if(!r1)return 'none';
      var g=r1.parentElement,de=document.documentElement,z=parseFloat(de.style.zoom)||1;
      for(var k=0;k<3;k++){var r=g.getBoundingClientRect(),w=r.width/z,h=r.height/z;
       var nz=Math.min(1,(innerWidth-10)/w,(innerHeight-10)/h);if(Math.abs(nz-z)<0.01)break;z=nz;de.style.zoom=String(z);}
      g.scrollIntoView({block:'center',inline:'center'});return z.toFixed(2);};
     window.__nbClose=function(){var d=document.querySelector('[role=dialog]');if(!d)return 'none';
      var c=d.querySelector('[aria-label=Close],[aria-label=close]');
      if(c)c.dispatchEvent(new MouseEvent('click',{bubbles:true,cancelable:true,view:window}));
      else document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));return 'closed';};
     window.__nbType=function(labels,delay){if(window.__nbTyping)return 'busy';window.__nbTyping=true;window.__nbTypeError='';var i=0;
      function press(l){var b=Array.from(document.querySelectorAll('button')).find(function(x){return (x.getAttribute('aria-label')||'').trim().split(/\\s+/)[0]===l;});
       if(!b)return false;b.click();try{b.animate([{transform:'scale(0.86)',filter:'brightness(0.8)'},{transform:'scale(1)'}],{duration:180});}catch(e){}return true;}
      (function next(){if(i>=labels.length){window.__nbTyping=false;return;}if(!press(labels[i++])){window.__nbTyping=false;window.__nbTypeError=labels[i-1];return;}setTimeout(next,delay);})();
      return 'ok';};
    })();
    """
    /// 一次读出棋盘、是否还在键入、有没有弹窗。
    public static let pollScript = pageHelpers + """
    (function(){var b=\(stateScript);return JSON.stringify({b:JSON.parse(b),t:!!window.__nbTyping,e:window.__nbTypeError||'',d:!!document.querySelector('[role=dialog]')});})()
    """
    public static func typeScript(_ labels: [String], delay: Double) -> String {
        let list = labels.map { "'\($0)'" }.joined(separator:",")
        return pageHelpers + "__nbFit();__nbType([\(list)],\(Int(delay*1000)))"
    }
    public static let closeScript = pageHelpers + "var r=__nbClose();setTimeout(function(){__nbFit();},500);r"
    public static let fitScript = pageHelpers + "__nbFit()"
    /// 网页键盘上的按键名（DELETE、ENTER 原样）。
    public static func keyLabels(_ text: String) -> [String] { text.compactMap { label($0) } }

    /// 每个网址开一个新窗口，按 columns×rows 铺满 frame（AppleScript 坐标：主屏左上角为原点）。
    public func openGrid(_ urls: [URL], columns: Int, rows: Int, frame: CGRect) async throws -> [ChromeTab] {
        guard let app = NSWorkspace.shared.urlForApplication(withBundleIdentifier:Self.bundleID) else { throw NerdleError("没有找到 Google Chrome。") }
        if !Self.isRunning {
            let config = NSWorkspace.OpenConfiguration();config.activates = true
            _ = try await NSWorkspace.shared.openApplication(at:app,configuration:config)
            for _ in 0..<40 {
                try await Task.sleep(nanoseconds:250_000_000)
                if Self.isRunning,(try? applescript("tell application \"Google Chrome\" to count windows")) != nil { break }
            }
        }
        let w = frame.width/CGFloat(columns),h = frame.height/CGFloat(rows)
        var body = ""
        for (i,url) in urls.enumerated() {
            let c = CGFloat(i%columns),r = CGFloat(i/columns)
            let x1 = Int(frame.minX+c*w),y1 = Int(frame.minY+r*h),x2 = Int(frame.minX+(c+1)*w),y2 = Int(frame.minY+(r+1)*h)
            body += """
              set nw to make new window
              set URL of active tab of nw to \(Self.quoted(url.absoluteString))
              set bounds of nw to {\(x1), \(y1), \(x2), \(y2)}
              set end of out to ((id of nw) as text) & "," & ((id of active tab of nw) as text)

            """
        }
        let result = try applescript("""
        tell application "Google Chrome"
          set out to {}
        \(body)
          activate
        end tell
        set AppleScript's text item delimiters to ";"
        return out as text
        """)
        let tabs = result.split(separator:";").compactMap { p -> ChromeTab? in
            let n = p.split(separator:",").compactMap { Int($0) };return n.count == 2 ? ChromeTab(window:n[0],tab:n[1]) : nil
        }
        guard tabs.count == urls.count else { throw NerdleError("Chrome 只打开了 \(tabs.count)/\(urls.count) 个窗口。") }
        return tabs
    }
    /// 一次 AppleScript 往返里在多个标签页执行脚本。某个标签页出错（例如还在加载、已被关闭）时对应结果为 nil；
    /// Chrome 没开启“允许 Apple 事件中的 JavaScript”时直接报错。
    public func run(_ jobs: [(ChromeTab,String)]) throws -> [String?] {
        guard !jobs.isEmpty else { return [] }
        guard Self.isRunning else { throw NerdleError("Google Chrome 已退出。") }
        var body = ""
        for (tab,js) in jobs {
            body += """
              try
                set end of out to ("ok:" & (execute (tab id \(tab.tab) of window id \(tab.window)) javascript \(Self.quoted(js))))
              on error m number n
                set end of out to ("err:" & n & ":" & m)
              end try

            """
        }
        let text = try applescript("""
        tell application "Google Chrome"
          set out to {}
        \(body)
        end tell
        set AppleScript's text item delimiters to (character id 30)
        return out as text
        """)
        let parts = text.components(separatedBy:"\u{1e}")
        return try jobs.indices.map { i in
            guard i < parts.count else { return nil }
            let p = parts[i]
            if p.hasPrefix("ok:") { return String(p.dropFirst(3)) }
            if p.contains("JavaScript") || p.contains("Apple Events") || p.hasPrefix("err:-1743") { throw NerdleError(Self.setupHint) }
            return nil
        }
    }
    @discardableResult public func dismissDialogs() throws -> Bool { try javascript(Self.dismissScript) == "dismissed" }
    public func press(_ key: Character) throws {
        guard let l = Self.label(key) else { throw NerdleError("无法输入字符 \(key)") }
        try pressLabel(l)
    }
    public func pressEnter() throws { try pressLabel("ENTER") }
    public func pressDelete() throws { try pressLabel("DELETE") }
    private func pressLabel(_ label: String) throws {
        guard try javascript(Self.pressScript(label)) == "ok" else { throw NerdleError("页面上没有找到“\(label)”键，网页结构可能已变化。") }
    }
}
