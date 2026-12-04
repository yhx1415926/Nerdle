import SwiftUI
import AppKit
import NerdleKit

/// Plays the official nerdlegame.com in Chrome, visibly: read the page, decide locally, click the page's keys one by one.
@MainActor final class WebDemoModel: ObservableObject {
    enum Brain: Hashable { case strategy(Strategy), learner(UUID) }
    struct LogLine: Identifiable { let id = UUID();let text: String;var error = false }
    /// true: generate a fresh random puzzle locally and open it as an official Pro link (repeatable);
    /// false: play today's daily puzzle of `variant` (only once per day).
    @Published var fresh = true
    @Published var freshLength = 8
    @Published var variant: WebVariant = .classic
    var length: Int { fresh ? freshLength : variant.length }
    @Published var brain: Brain = .strategy(.expected)
    @Published private(set) var board: WebBoard?
    @Published private(set) var typed = ""
    @Published private(set) var log: [LogLine] = []
    @Published private(set) var running = false { didSet { if running != oldValue { updatePanel() } } }
    /// 演示打开过 Nerdle 网页且还没关：演示结束后悬浮条留着，方便一键全部关闭。
    @Published private(set) var pagesOpen = false { didSet { if pagesOpen != oldValue { updatePanel() } } }
    private func updatePanel() { running || pagesOpen ? StopPanel.shared.show(self) : StopPanel.shared.hide() }
    /// 收起悬浮条（网页保留）。
    func dismissPanel() { if !running { pagesOpen = false } }
    /// 停止演示，并关闭 Chrome 里所有 Nerdle 网页。
    func closeAllPages() {
        let running = task
        running?.cancel()
        Task {
            await running?.value
            do {
                let n = try bridge.closeNerdlePages()
                say(n == 0 ? "没有打开的 Nerdle 网页" : "关闭了 \(n) 个 Nerdle 网页")
                board = nil;boards = []
            } catch { say(error.localizedDescription,error:true) }
            pagesOpen = false
        }
    }
    @Published var keyDelay = 0.3
    /// 随机新题时，按 4×3 开 12 个 Chrome 窗口铺满屏幕，12 局同时键入。
    @Published var grid = false { didSet { if grid && !oldValue { keyDelay = 0.1 } } }
    static let gridColumns = 4,gridRows = 3
    @Published private(set) var boards: [WebBoard?] = []
    private var task: Task<Void,Never>?
    private let bridge = ChromeBridge()

    func stop() { task?.cancel() }
    private func say(_ text: String,error: Bool = false) { log.append(LogLine(text:text,error:error)) }

    func start(engine: NerdleEngine,training: TrainingModel) {
        guard !running else { return }
        running = true;log = [];typed = ""
        let variant = variant,brain = brain,fresh = fresh,expected = length
        if fresh && grid { boards = [];board = nil;task = Task { defer { running = false };await runGrid(engine:engine,training:training,brain:brain,length:expected) };return }
        boards = []
        task = Task {
            defer { running = false;typed = "" }
            do {
                if fresh {
                    let puzzle = try await engine.random(length:expected,commutative:false)
                    say("本地随机出一道 \(expected) 格新题，生成官方 Pro 链接（求解器看不到答案）")
                    let url = try await ProLink.generate(equation:puzzle.answer)
                    let how = try await bridge.show(url);pagesOpen = true
                    say("\(how)：\(url.absoluteString)")
                    try await Task.sleep(nanoseconds:1_500_000_000)
                } else {
                    let how = try await bridge.show(variant.url,reuse:"https://\(variant.url.host!)/");pagesOpen = true
                    say("\(how)：\(variant.url.absoluteString)")
                }
                var current: WebBoard?
                for attempt in 0..<30 {               // the page needs a moment to load
                    try Task.checkCancellation()
                    if let b = try? bridge.state() { current = b;break }
                    if attempt == 29 { _ = try bridge.state() }
                    try await Task.sleep(nanoseconds:500_000_000)
                }
                if try bridge.dismissDialogs() { say("关闭了开场说明");try await Task.sleep(nanoseconds:600_000_000) }
                guard var b = current else { return }
                b = try bridge.state();board = b
                guard b.length == expected else { throw NerdleError("页面是 \(b.length) 格，与所选模式不符。") }
                if b.over { throw NerdleError(b.won ? "今天这道每日题已经做完了，官网会一直显示它。请改用“随机新题”。" : "今天这道每日题的机会已用完。请改用“随机新题”。") }
                if !b.rows.isEmpty { say("页面上已有 \(b.rows.count) 行，接着往下解") }
                while !b.over {
                    try Task.checkCancellation()
                    for _ in 0..<b.pending.count { try bridge.pressDelete();try await Task.sleep(nanoseconds:120_000_000) }
                    let guess: String,detail: String
                    switch brain {
                    case .strategy(let s):
                        let advice = try await engine.advise(length:b.length,rows:b.rows,strategy:s,commutative:false)
                        guess = advice.guess
                        detail = "\(s.code) 在 \(advice.candidates.formatted()) 个候选中选择，期望信息量 \(String(format:"%.2f",advice.entropy)) bit"
                    case .learner(let id):
                        guard let g = training.suggest(id,rows:b.rows) else { throw NerdleError("学习器无法给出建议（长度不符或候选为空）。") }
                        guess = g;detail = "学习器“\(training.record(id)?.name ?? "")”的贪心选择"
                    }
                    say("第 \(b.rows.count+1) 步：\(guess.equationDisplay) · \(detail)")
                    for ch in guess {
                        try Task.checkCancellation()
                        try bridge.press(ch);typed.append(ch)
                        try await Task.sleep(nanoseconds:UInt64(keyDelay*1_000_000_000))
                    }
                    try bridge.pressEnter()
                    let before = b.rows.count
                    var waited = 0.0
                    repeat {
                        try await Task.sleep(nanoseconds:400_000_000);waited += 0.4
                        b = try bridge.state()
                    } while b.rows.count == before && waited < 8
                    typed = "";board = b
                    guard b.rows.count > before else { throw NerdleError("网页没有接受 \(guess.equationDisplay)。") }
                    if let row = b.rows.last { say("　反馈 " + row.colors.map { ["⬛","🟪","🟩"][$0] }.joined()) }
                }
                say(b.won ? "完成：\(b.rows.count) 步解出" : "六次机会已用完",error:!b.won)
            } catch is CancellationError { say("已停止")
            } catch { say(error.localizedDescription,error:true) }
        }
    }

    /// 一个窗口里那一局的进度。
    private struct Slot {
        let tab: ChromeTab
        var board: WebBoard?
        var sentRows: Int? = nil        // 发出猜测时已有的行数；等行数变多再出下一手
        var sentAt = Date.distantPast
        var overAt: Date? = nil
        var sawDialog = false
        var done = false
        var failed = false
    }
    /// 主屏去掉菜单栏和程序坞后的区域，换成 AppleScript 用的左上角原点坐标。
    private static func gridFrame() -> CGRect {
        guard let screen = NSScreen.main else { return CGRect(x:0,y:25,width:1440,height:875) }
        let v = screen.visibleFrame,full = screen.frame
        return CGRect(x:v.minX,y:full.maxY-v.maxY,width:v.width,height:v.height)
    }
    private func runGrid(engine: NerdleEngine,training: TrainingModel,brain: Brain,length: Int) async {
        let count = Self.gridColumns*Self.gridRows,delay = keyDelay
        do {
            var answers: [String] = []
            for _ in 0..<count { answers.append(try await engine.random(length:length,commutative:false).answer) }
            say("本地随机出 \(count) 道 \(length) 格新题，生成官方 Pro 链接（求解器看不到答案）")
            let urls = try await withThrowingTaskGroup(of:(Int,URL).self) { group in
                for (i,a) in answers.enumerated() { group.addTask { (i,try await ProLink.generate(equation:a)) } }
                var list = [URL?](repeating:nil,count:count)
                for try await (i,url) in group { list[i] = url }
                return list.compactMap { $0 }
            }
            try Task.checkCancellation()
            let tabs = try await bridge.openGrid(urls,columns:Self.gridColumns,rows:Self.gridRows,frame:Self.gridFrame());pagesOpen = true
            say("在屏幕上按 \(Self.gridColumns)×\(Self.gridRows) 铺开 \(count) 个 Chrome 窗口，每键 \(String(format:"%.1f",delay)) 秒")
            var slots = tabs.map { Slot(tab:$0) }
            boards = Array(repeating:nil,count:count)
            let started = Date()
            while slots.contains(where: { !$0.done && !$0.failed }) {
                try Task.checkCancellation()
                let live = slots.indices.filter { !slots[$0].done && !slots[$0].failed }
                let replies = try bridge.run(live.map { (slots[$0].tab,ChromeBridge.pollScript) })
                var actions: [(ChromeTab,String)] = []
                for (k,i) in live.enumerated() {
                    guard let text = replies[k] else {
                        if slots[i].board != nil { slots[i].failed = true;say("窗口 \(i+1)：标签页已关闭",error:true) }
                        continue
                    }
                    guard let data = text.data(using:.utf8),let poll = try? JSONSerialization.jsonObject(with:data) as? [String:Any],
                          let inner = try? JSONSerialization.data(withJSONObject:poll["b"] ?? [:]),let b = try? WebBoard.parse(String(decoding:inner,as:UTF8.self)) else { continue }  // 还在加载
                    let typing = poll["t"] as? Bool ?? false,dialog = poll["d"] as? Bool ?? false,typeError = poll["e"] as? String ?? ""
                    if slots[i].board == nil {
                        guard b.length == length else { slots[i].failed = true;say("窗口 \(i+1)：页面是 \(b.length) 格，与所选长度不符",error:true);continue }
                        actions.append((slots[i].tab,ChromeBridge.fitScript))
                    }
                    slots[i].board = b;boards[i] = b
                    if !typeError.isEmpty { slots[i].failed = true;say("窗口 \(i+1)：页面上没有找到“\(typeError)”键",error:true);continue }
                    if typing { continue }
                    // 弹窗（开场说明或祝贺）一律关掉，露出下面的棋盘
                    if dialog { if b.over { slots[i].sawDialog = true };actions.append((slots[i].tab,ChromeBridge.closeScript));continue }
                    if b.over {
                        if slots[i].overAt == nil {
                            slots[i].overAt = Date()
                            say(b.won ? "窗口 \(i+1)：\(b.rows.count) 步解出 \(b.rows.last!.equation.equationDisplay)" : "窗口 \(i+1)：六次机会已用完",error:!b.won)
                        }
                        // 祝贺弹窗出现并关掉后（或 6 秒内没出现）就算完成
                        if slots[i].sawDialog || Date().timeIntervalSince(slots[i].overAt!) > 6 { slots[i].done = true;actions.append((slots[i].tab,ChromeBridge.fitScript)) }
                        continue
                    }
                    if let sent = slots[i].sentRows,b.rows.count <= sent {
                        if Date().timeIntervalSince(slots[i].sentAt) > 8 { slots[i].failed = true;say("窗口 \(i+1)：网页没有接受这次猜测",error:true) }
                        continue
                    }
                    let guess: String
                    switch brain {
                    case .strategy(let s): guess = try await engine.advise(length:b.length,rows:b.rows,strategy:s,commutative:false).guess
                    case .learner(let id):
                        guard let g = training.suggest(id,rows:b.rows) else { slots[i].failed = true;say("窗口 \(i+1)：学习器无法给出建议",error:true);continue }
                        guess = g
                    }
                    let labels = Array(repeating:"DELETE",count:b.pending.count)+ChromeBridge.keyLabels(guess)+["ENTER"]
                    actions.append((slots[i].tab,ChromeBridge.typeScript(labels,delay:delay)))
                    slots[i].sentRows = b.rows.count;slots[i].sentAt = Date()
                }
                if !actions.isEmpty { _ = try bridge.run(actions) }
                try await Task.sleep(nanoseconds:150_000_000)
            }
            let finished = slots.compactMap { $0.board }.filter(\.won)
            let steps = finished.map { $0.rows.count }
            let summary = steps.isEmpty ? "" : "，平均 \(String(format:"%.2f",Double(steps.reduce(0,+))/Double(steps.count))) 步，最多 \(steps.max()!) 步"
            say("完成：\(finished.count)/\(count) 局解出\(summary)，用时 \(String(format:"%.1f",Date().timeIntervalSince(started))) 秒",error:finished.count < count)
        } catch is CancellationError { say("已停止")
        } catch { say(error.localizedDescription,error:true) }
    }
}

struct WebDemoView: View {
    @EnvironmentObject var model: AppModel
    @EnvironmentObject var training: TrainingModel
    @EnvironmentObject var web: WebDemoModel
    @Environment(\.compactLayout) private var compact
    var body: some View {
        VStack(alignment:.leading,spacing:0) {
            PageTitle(title:"官网演示",subtitle:"在 Chrome 中打开 nerdlegame.com，直接读取网页上的棋盘，一键一键地按下官网键盘。") { Chip(text:"仅作演示",color:Palette.purple) }
            let layout = compact ? AnyLayout(VStackLayout(alignment:.leading,spacing:20)) : AnyLayout(HStackLayout(alignment:.top,spacing:20))
            layout {
                Paper {
                    VStack(alignment:.leading,spacing:18) {
                        Text("设置").font(.system(size:16,weight:.semibold))
                        Picker("题目",selection:$web.fresh) { Text("随机新题").tag(true);Text("官网每日题").tag(false) }.pickerStyle(.segmented)
                        if web.fresh {
                            Picker("长度",selection:$web.freshLength) { ForEach(5...10,id:\.self) { Text("\($0) 格").tag($0) } }
                            Text("每次在本地随机出题，通过官方出题服务生成 Pro 链接并在新标签页打开，可以反复演示。").font(.system(size:10)).foregroundStyle(Palette.secondary)
                            Toggle("铺满屏幕：4×3 共 12 局同时演示",isOn:$web.grid).toggleStyle(.switch)
                            if web.grid { Text("开 12 个 Chrome 窗口铺满屏幕，页面自动缩放到窗口大小，12 局同时键入；解出后关掉祝贺弹窗，停在全绿的棋盘。").font(.system(size:10)).foregroundStyle(Palette.secondary) }
                        } else {
                            Picker("模式",selection:$web.variant) { ForEach(WebVariant.allCases) { Text($0.title).tag($0) } }
                            Text("每日题每天只有一道，做完后官网会一直显示已完成的棋盘。官网 Maxi（10 格）使用括号和平方/立方，本地规则不支持；10 格请用“随机新题”。").font(.system(size:10)).foregroundStyle(Palette.secondary)
                        }
                        Picker("由谁来猜",selection:$web.brain) {
                            Section("数学策略") { ForEach(Strategy.allCases.filter { $0 != .value && $0 != .policy }) { s in Text("\(s.code) · \(s.title)").tag(WebDemoModel.Brain.strategy(s)) } }
                            Section("自主学习器") { ForEach(training.records.filter { $0.config.length == web.length }) { r in Text(r.name).tag(WebDemoModel.Brain.learner(r.id)) } }
                        }
                        HStack { Text("按键间隔");Slider(value:$web.keyDelay,in:0.1...1);Text(String(format:"%.1f 秒",web.keyDelay)).monospacedDigit().frame(width:50) }
                        HStack {
                            Button(web.running ? "停止":"开始演示") { web.running ? web.stop() : web.start(engine:model.engine,training:training) }.buttonStyle(PrimaryStyle(secondary:web.running))
                            Spacer()
                            Button { web.closeAllPages() } label: { Label("关闭全部 Nerdle 网页",systemImage:"xmark.rectangle") }.buttonStyle(.plain).font(.system(size:11)).foregroundStyle(Palette.secondary).help("停止演示，并关闭 Chrome 里所有 nerdlegame.com 的标签页")
                        }
                        Divider()
                        Label("演示时随时可以停止：屏幕顶部的浮动条，或按 ⌥⌘.（全局快捷键）",systemImage:"stop.circle").font(.system(size:11)).foregroundStyle(Palette.sage)
                        Label("第一次使用前",systemImage:"info.circle").font(.system(size:12,weight:.medium))
                        Text("1. Chrome 菜单栏：显示 › 开发者 › 允许 Apple 事件中的 JavaScript。\n2. 首次控制时 macOS 会询问是否允许 Nerdle 控制 Google Chrome，请选择允许。\n3. “随机新题”会联网请求官方出题服务；“官网每日题”会用掉你当天的那道题。").font(.system(size:11)).foregroundStyle(Palette.secondary).lineSpacing(5)
                    }.font(.system(size:12))
                }.frame(width:compact ? nil:340)
                Paper {
                    VStack(alignment:.leading,spacing:18) {
                        HStack { Text("网页棋盘镜像").font(.system(size:16,weight:.semibold));Spacer();if web.running { ProgressView().controlSize(.small) } }
                        if !web.boards.isEmpty {
                            LazyVGrid(columns:Array(repeating:GridItem(.flexible(),spacing:10),count:WebDemoModel.gridColumns),spacing:12) {
                                ForEach(web.boards.indices,id:\.self) { i in
                                    if let b = web.boards[i] { EquationBoard(length:b.length,rows:b.rows,cursor:-1,rowCount:b.rowCount,size:b.length > 8 ? 11:13) }
                                    else { ProgressView().controlSize(.small).frame(height:80) }
                                }
                            }
                        } else if let b = web.board {
                            EquationBoard(length:b.length,rows:b.rows,draft:web.typed,cursor:-1,rowCount:b.rowCount,size:40).frame(maxWidth:.infinity)
                        } else {
                            EmptyState(icon:"globe",title:"尚未连接网页",detail:"开始后会在 Chrome 中打开或切换到所选模式的官网标签页。")
                        }
                        if !web.log.isEmpty {
                            Divider()
                            ScrollViewReader { proxy in
                                ScrollView {
                                    VStack(alignment:.leading,spacing:6) { ForEach(web.log) { line in Text(line.text).foregroundStyle(line.error ? Palette.amber:Palette.ink).id(line.id).textSelection(.enabled) } }.frame(maxWidth:.infinity,alignment:.leading)
                                }.frame(height:170).onChange(of:web.log.count) { if let last = web.log.last { proxy.scrollTo(last.id,anchor:.bottom) } }
                            }.font(.system(size:12))
                        }
                    }
                }.frame(maxWidth:.infinity)
            }
        }
        .onChange(of:web.length) {
            if case .learner(let id) = web.brain,training.record(id)?.config.length != web.length { web.brain = .strategy(.expected) }
        }
        .task { await training.restore() }
    }
}
