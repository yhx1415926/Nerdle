import SwiftUI
import NerdleKit
import AppKit
import UniformTypeIdentifiers

enum Destination: String, CaseIterable, Identifiable {
    case home, game, solver, assistant, benchmark, training, web, learning, statistics, help
    var id: String { rawValue }
    var title: String { ["home":"开始","game":"猜等式","solver":"机器解题","assistant":"解题辅助","benchmark":"策略比较","training":"自主学习","web":"官网演示","learning":"学习实验","statistics":"我的记录","help":"规则与设置"][rawValue]! }
    var icon: String { ["home":"square.grid.2x2","game":"square.grid.3x3","solver":"sparkles","assistant":"hand.point.up.left","benchmark":"chart.bar.xaxis","training":"brain.head.profile","web":"globe","learning":"brain","statistics":"chart.xyaxis.line","help":"slider.horizontal.3"][rawValue]! }
}
struct PlayStatistics: Codable {
    var completed: [UUID] = []
    var won = 0
    var streak = 0
    var best = 0
    var hints = 0
    var distribution = [Int](repeating:0,count:7)

    mutating func normalize() {
        var seen = Set<UUID>()
        completed = completed.filter { seen.insert($0).inserted }
        won = min(max(0,won),completed.count)
        best = min(max(0,best),won)
        streak = min(max(0,streak),best)
        hints = min(max(0,hints),completed.count)
        var remaining = won
        distribution = (0...6).map { index in
            guard index > 0,index < distribution.count else { return 0 }
            let count = min(max(0,distribution[index]),remaining)
            remaining -= count
            return count
        }
    }
}
enum EditorMode: String, Identifiable { case custom, share;var id: String { rawValue } }

@MainActor final class AppModel: ObservableObject {
    let engine = NerdleEngine()
    @Published var destination: Destination = .home
    @Published var busy = false
    @Published var note = ""
    @Published var noteIsError = false
    @Published var game: GameSession?
    @Published var input = "" {
        didSet { inputCursor = min(inputCursor,input.count);defaults.set(input,forKey:"draft") }
    }
    @Published var inputCursor = 0
    @Published var hint: String?
    @Published var assets: [Int:AssetStatus] = [:]
    @Published var length = 10 { didSet { defaults.set(length,forKey:"length");prewarm() } }
    @Published var difficulty: PuzzleDifficulty = .any { didSet { defaults.set(difficulty.rawValue,forKey:"difficulty") } }
    @Published var strategy: Strategy = .expected { didSet { if strategy != oldValue { prewarm() } } }
    @Published var commutative = true { didSet { if commutative != oldValue { prewarm() } } }
    @Published var useAnimations = true
    @Published var editor: EditorMode?
    @Published var showDifficulty = false
    @Published var editorText = ""
    @Published var editorError = ""
    @Published var createdPuzzle: Puzzle?
    @Published var officialLink: URL?
    @Published var demo: DemoSnapshot?
    @Published var demoSelected = 0
    @Published var autoplay = false
    @Published var reveal = false
    @Published var assistant: SessionSnapshot?
    @Published var assistInput = ""
    @Published var assistColors: [Int] = []
    @Published var assistEditing = false
    @Published var assistCursor = 0
    @Published var benchmark: [BenchmarkResult] = []
    @Published var benchmarkRunning = false
    @Published var benchmarkProgress = 0.0
    @Published var benchmarkLabel = ""
    @Published var benchmarkSample = 50
    @Published var benchmarkStrategies: Set<Strategy> = [.frequency,.expected]
    @Published var stats = PlayStatistics()
    @Published var history: [GameSession] = []
    @Published var learningLength = 8
    var operation: Task<Void,Never>?
    var playback: Task<Void,Never>?
    var benchTask: Task<Void,Never>?
    private var activityID: UUID?
    private let defaults: UserDefaults
    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        if defaults.object(forKey:"commutative") != nil { commutative = defaults.bool(forKey:"commutative") }
        if defaults.object(forKey:"animations") != nil { useAnimations = defaults.bool(forKey:"animations") }
        let savedLength = defaults.integer(forKey:"length")
        length = (5...10).contains(savedLength) ? savedLength : 10
        difficulty = PuzzleDifficulty(rawValue:defaults.integer(forKey:"difficulty")) ?? .any
        strategy = defaults.object(forKey:"strategy") == nil ? .expected : Strategy(rawValue:defaults.integer(forKey:"strategy")) ?? .expected
        if let data = defaults.data(forKey:"game") {
            do { game = try NerdleEngine.restored(JSONDecoder().decode(GameSession.self,from:data)) }
            catch { note = "上次对局存档无法恢复，可以开始一道新题。";noteIsError = true }
        }
        if let game,game.status == .playing {
            let draft = Self.normalizedInput(defaults.string(forKey:"draft") ?? "")
            if draft.count <= game.puzzle.length,draft.allSatisfy({ "0123456789+-*/=".contains($0) }) { input = draft;inputCursor = draft.count }
        }
        if let data = defaults.data(forKey:"stats"),var restored = try? JSONDecoder().decode(PlayStatistics.self,from:data) { restored.normalize();stats = restored }
        if let data = defaults.data(forKey:"history"),let saved = try? JSONDecoder().decode([GameSession].self,from:data) {
            var seen = Set<UUID>()
            history = Array(saved.compactMap { try? NerdleEngine.restored($0) }.filter { $0.status != .playing && seen.insert($0.puzzle.id).inserted }.prefix(50))
        }
        if let game,game.status != .playing { record(game) }
    }
    func saveSettings() { defaults.set(commutative,forKey:"commutative");defaults.set(strategy.rawValue,forKey:"strategy");defaults.set(useAnimations,forKey:"animations");defaults.set(length,forKey:"length");defaults.set(difficulty.rawValue,forKey:"difficulty") }
    func saveGame() { defaults.set(try? JSONEncoder().encode(game),forKey:"game") }
    func message(_ text: String, error: Bool = false) { note = text;noteIsError = error }
    func run(clearMessage: Bool = true, _ action: @escaping @MainActor () async throws -> Void) {
        guard !busy,!benchmarkRunning else { message("正在完成当前操作，请稍后重试。",error:true);return }
        let id = UUID();activityID = id;busy = true
        if clearMessage { note = "";noteIsError = false }
        operation = Task {
            defer { if activityID == id { busy = false;activityID = nil;operation = nil } }
            do { try Task.checkCancellation();try await action() }
            catch is CancellationError {} catch { message(error.localizedDescription,error:true) }
        }
    }
    func warm(lengths: [Int] = [10,8]) {
        guard !busy,!benchmarkRunning,lengths.contains(where: { assets[$0] == nil }) else { prewarm();return }
        // Preparing assets is automatic startup work; keep any save-recovery warning visible.
        run(clearMessage:false) {
            for length in lengths where self.assets[length] == nil {
                self.assets[length] = try await self.engine.status(length)
            }
            self.prewarm()
        }
    }
    /// 后台算好当前长度、策略、交换律下空盘面的第一手和建议；不占用 busy，界面照常可用。
    func prewarm() {
        let engine = engine,length = length,strategy = strategy,commutative = commutative
        guard available(strategy,length:length) else { return }
        Task.detached(priority:.utility) { await engine.prewarm(length:length,strategy:strategy,commutative:commutative) }
    }
    /// 演示的一步先显示，右侧建议在后台算好后补上。
    private func showDemo(_ updated: DemoSnapshot) {
        var merged = updated
        if let old = demo,old.token == updated.token {
            for i in merged.moves.indices where !merged.moves[i].suggestionsReady && old.moves.indices.contains(i) && old.moves[i].suggestionsReady {
                merged.moves[i].suggestions = old.moves[i].suggestions;merged.moves[i].suggestionsReady = true
            }
        }
        demo = merged;demoSelected = max(0,merged.moves.count-1)
        guard let last = merged.moves.last,!last.suggestionsReady else { return }
        let token = merged.token,move = last.id,engine = engine
        Task {
            guard let list = try? await engine.demoSuggestions(token:token,move:move) else { return }
            guard var d = self.demo,d.token == token,d.moves.indices.contains(move-1) else { return }
            d.moves[move-1].suggestions = list;d.moves[move-1].suggestionsReady = true;self.demo = d
        }
    }
    func available(_ strategy: Strategy, length: Int? = nil) -> Bool {
        let length = length ?? self.length
        return strategy == .value ? assets[length]?.value ?? false : strategy == .policy ? assets[length]?.policy ?? false : true
    }
    func start(daily: Bool = false, length: Int? = nil, difficulty: PuzzleDifficulty? = nil) {
        let size = length ?? self.length;let level = difficulty ?? self.difficulty;let commutative = commutative
        run { let puzzle: Puzzle
            if daily { puzzle = try await self.engine.daily(length:size,commutative:commutative) } else { puzzle = try await self.engine.random(length:size,difficulty:level,commutative:commutative) };self.play(puzzle) }
    }
    func play(_ puzzle: Puzzle) { game = GameSession(puzzle:puzzle);input = "";inputCursor = 0;hint = nil;length = puzzle.length;difficulty = puzzle.difficulty;createdPuzzle = nil;officialLink = nil;destination = .game;note = "";saveGame() }
    func openEditor(_ mode: EditorMode) { guard !busy,!benchmarkRunning else { message("正在完成当前操作，请稍后重试。",error:true);return };note = "";editorText = "";editorError = "";createdPuzzle = nil;officialLink = nil;editor = mode }
    func createPuzzle() {
        let text = editorText, mode = editor
        run { do { let p: Puzzle
            if mode == .share { p = try await self.engine.imported(text,commutative:self.commutative) } else { p = try await self.engine.custom(text,commutative:self.commutative) }
            if mode == .share { self.editor = nil;self.play(p) } else { self.createdPuzzle = p;self.editorError = "" }
        } catch { self.editorError = error.localizedDescription } }
    }
    func key(_ text: String) {
        // 一局结束后（或还没开局）：R 或 Return 直接开下一道随机题
        if !busy,game?.status != .playing,text == "r" || text == "enter" { start();return }
        guard !busy,let game,game.status == .playing else { return }
        switch text {
        case "left": setInputCursor(inputCursor-1)
        case "right": setInputCursor(inputCursor+1)
        case "home": setInputCursor(0)
        case "end": setInputCursor(input.count)
        case "clear": input = "";inputCursor = 0;note = ""
        case "delete":
            guard inputCursor > 0 else { return }
            let next = inputCursor-1
            input.remove(at:input.index(input.startIndex,offsetBy:next));inputCursor = next;note = ""
        case "forwardDelete":
            guard inputCursor < input.count else { return }
            input.remove(at:input.index(input.startIndex,offsetBy:inputCursor));note = ""
        case "enter": submit()
        case "paste": pasteInput()
        default:
            let normalized = Self.normalizedInput(text)
            guard !normalized.isEmpty,normalized.allSatisfy({ "0123456789+-*/=".contains($0) }) else { return }
            guard input.count+normalized.count <= game.puzzle.length else { message("已填满 \(game.puzzle.length) 格，请先删除要修改的字符。",error:true);return }
            let next = inputCursor+normalized.count
            input.insert(contentsOf:normalized,at:input.index(input.startIndex,offsetBy:inputCursor));inputCursor = next;note = ""
        }
    }
    func setInputCursor(_ index: Int) { inputCursor = min(max(0,index),input.count) }
    static func normalizedInput(_ text: String) -> String {
        String(text.compactMap { c -> Character? in
            if c.isWhitespace { return nil }
            switch c {
            case "×","x","X","＊": return "*"
            case "÷",":","／": return "/"
            case "−","－": return "-"
            case "＋": return "+"
            case "＝": return "="
            default:
                if let digit = c.wholeNumberValue,(0...9).contains(digit) { return Character(String(digit)) }
                return c
            }
        })
    }
    func pasteInput() {
        guard let text = NSPasteboard.general.string(forType:.string) else { message("剪贴板里没有可粘贴的等式。",error:true);return }
        pasteInput(text)
    }
    func pasteInput(_ text: String) {
        guard !busy,let game,game.status == .playing else { return }
        let normalized = Self.normalizedInput(text)
        guard !normalized.isEmpty,normalized.allSatisfy({ "0123456789+-*/=".contains($0) }) else { message("只能粘贴数字、四则运算符和等号。",error:true);return }
        guard normalized.count <= game.puzzle.length else { message("这道题最多 \(game.puzzle.length) 格；粘贴内容有 \(normalized.count) 个字符。",error:true);return }
        input = normalized;inputCursor = input.count;message("已粘贴，可继续编辑后提交")
    }
    func submit() {
        guard let game else { return };let text = input
        run { let updated = try await self.engine.submit(game,equation:text)
            withAnimation(self.useAnimations ? .easeInOut(duration:0.25):nil) { self.game = updated;self.input = "";self.hint = nil }
            self.saveGame();self.record(updated)
        }
    }
    func record(_ game: GameSession) {
        guard game.status != .playing else { return }
        if !history.contains(where: { $0.puzzle.id == game.puzzle.id }) {
            history.insert(game,at:0);history = Array(history.prefix(50))
            defaults.set(try? JSONEncoder().encode(history),forKey:"history")
        }
        guard !stats.completed.contains(game.puzzle.id) else { return }
        stats.normalize()
        stats.completed.append(game.puzzle.id)
        if game.usedHint { stats.hints += 1 }
        if game.status == .won { stats.won += 1;stats.streak += 1;stats.best = max(stats.best,stats.streak);stats.distribution[min(6,game.rows.count)] += 1 } else { stats.streak = 0 }
        defaults.set(try? JSONEncoder().encode(stats),forKey:"stats")
    }
    func requestHint() {
        guard var game,game.status == .playing else { return };let selected = available(strategy,length:game.puzzle.length) ? strategy : .expected
        run { let text = try await self.engine.hint(game,strategy:selected);game.usedHint = true;self.game = game;self.hint = text;self.saveGame() }
    }
    func useHint() { guard !busy,game?.status == .playing else { return };if let hint { input = hint;inputCursor = input.count;self.hint = nil } }
    func copy(_ text: String) { NSPasteboard.general.clearContents();NSPasteboard.general.setString(text,forType:.string);message("已复制") }
    func scoreText() -> String {
        guard let game else { return "" }
        return "Nerdle \(game.puzzle.length) · \(game.status == .won ? String(game.rows.count):"X")/6\(game.usedHint ? " · 使用提示":"")\n" + game.rows.map { $0.colors.map { ["⬜","🟪","🟩"][min(2,max(0,$0))] }.joined() }.joined(separator:"\n") + "\n" + game.puzzle.shareCode
    }
    func startDemo(puzzle: Puzzle? = nil) {
        guard !autoplay else { message("请先暂停当前演示。",error:true);return }
        let old = demo?.token,length = length,commutative = commutative,strategy = strategy
        run {
            let p: Puzzle
            if let puzzle { p = puzzle } else { p = try await self.engine.random(length:length,commutative:commutative) }
            self.assets[p.length] = try await self.engine.status(p.length)
            let selected = self.available(strategy,length:p.length) ? strategy : .expected
            let replacement = try await self.engine.demo(puzzle:p,strategy:selected)
            if let old { await self.engine.close(old) }
            self.demo = replacement;self.demoSelected = 0;self.destination = .solver;self.reveal = false
        }
    }
    func stepDemo() {
        guard let demo,!demo.done else { return }
        run { let updated = try await self.engine.step(token:demo.token);self.showDemo(updated) }
    }
    func togglePlayback() {
        if autoplay { stopPlayback();return }
        guard let token = demo?.token,demo?.done == false,!busy,!benchmarkRunning else { return }
        let id = UUID();activityID = id;autoplay = true;busy = true;note = "";noteIsError = false
        playback = Task {
            defer { if activityID == id { busy = false;autoplay = false;activityID = nil;playback = nil } }
            do {
                while !Task.isCancelled,let current = demo,!current.done,current.token == token {
                    let updated = try await engine.step(token:token)
                    // A finished step stays visible when pausing, keeping the UI in sync with the engine.
                    guard activityID == id,demo?.token == token else { return }
                    showDemo(updated)
                    if updated.done { break }
                    try await Task.sleep(nanoseconds:850_000_000)
                }
            } catch is CancellationError {} catch { message(error.localizedDescription,error:true) }
        }
    }
    func stopPlayback() { playback?.cancel();autoplay = false }
    /// 机器解题页的键盘：R 新题，Return 下一步（结束后开新题），空格 自动演示/暂停，← → 查看各步。
    func solverKey(_ key: String) {
        switch key {
        case "r":
            if autoplay { let p = playback;stopPlayback();Task { await p?.value;self.startDemo() } }
            else if !busy { startDemo() }
        case "enter":
            guard !busy,!autoplay else { return }
            if let demo,!demo.done { stepDemo() } else { startDemo() }
        case "space":
            if autoplay { stopPlayback() } else if !busy,demo?.done == false { togglePlayback() }
        case "left": if demoSelected > 0 { demoSelected -= 1 }
        case "right": if let demo,demoSelected+1 < demo.moves.count { demoSelected += 1 }
        default: break
        }
    }
    func startAssistant() {
        let old = assistant?.token,length = length,strategy = strategy,commutative = commutative
        run { self.assets[length] = try await self.engine.status(length)
            let selected = self.available(strategy,length:length) ? strategy : .expected
            let s = try await self.engine.assistant(length:length,strategy:selected,commutative:commutative)
            if let old { await self.engine.close(old) }
            self.assistant = s;self.assistInput = s.recommended ?? "";self.assistColors = Array(repeating:0,count:s.length);self.assistEditing = false;self.assistCursor = 0;self.destination = .assistant
        }
    }
    func editAssist() {
        guard !busy,let assistant,!assistant.solved else { return }
        do { _ = try NerdleEngine.symbols(assistInput,length:assistant.length);assistEditing = true;assistCursor = 0;assistColors = Array(repeating:0,count:assistant.length);note = "" }
        catch { message(error.localizedDescription,error:true) }
    }
    func color(_ value: Int) { guard !busy,assistColors.indices.contains(assistCursor),(0...2).contains(value) else { return };assistColors[assistCursor] = value;assistCursor = min(assistCursor+1,assistColors.count-1) }
    func submitFeedback() {
        guard let assistant else { return };let input = assistInput,colors = assistColors
        run { let s = try await self.engine.feedback(token:assistant.token,equation:input,colors:colors);self.assistant = s;self.assistInput = s.recommended ?? "";self.assistColors = Array(repeating:0,count:s.length);self.assistEditing = false;self.assistCursor = 0 }
    }
    func undoFeedback() {
        guard let assistant else { return }
        run { let (s,removed) = try await self.engine.undo(token:assistant.token);self.assistant = s
            if let removed { self.assistInput = removed.equation;self.assistColors = removed.colors;self.assistEditing = true;self.assistCursor = 0 }
        }
    }
    func runBenchmark() {
        guard !benchmarkRunning,!busy else { return }
        let length = length,count = benchmarkSample,commutative = commutative,strategies = Strategy.allCases.filter { benchmarkStrategies.contains($0) && available($0) }
        guard !strategies.isEmpty else { message("请先选择当前长度可用的策略。",error:true);return }
        benchmarkRunning = true;benchmark = [];benchmarkProgress = 0;benchmarkLabel = "正在准备…"
        let receiver = self
        benchTask = Task { defer { benchmarkRunning = false;benchTask = nil };do {
            benchmark = try await engine.benchmark(length:length,count:count,strategies:strategies,commutative:commutative) { progress in await receiver.receive(progress) };benchmarkLabel = "比较完成"
        } catch is CancellationError { benchmarkLabel = "已停止，已完成的结果保留" } catch { benchmarkLabel = "比较未完成";message(error.localizedDescription,error:true) } }
    }
    func receive(_ progress: BenchmarkProgress) { benchmark = progress.results;benchmarkProgress = progress.total > 0 ? min(1,max(0,Double(progress.finished)/Double(progress.total))) : 0;benchmarkLabel = "\(progress.strategy.code) \(progress.strategy.title) · \(progress.finished)/\(progress.total)" }
    func cancelBenchmark() { benchTask?.cancel();benchmarkLabel = "正在停止当前一步…" }
    func export<T:Encodable>(_ value: T, name: String) {
        let panel = NSSavePanel();panel.allowedContentTypes = [.json];panel.nameFieldStringValue = name
        guard panel.runModal() == .OK,let url = panel.url else { return }
        do { let encoder = JSONEncoder();encoder.outputFormatting = [.prettyPrinted,.sortedKeys];try encoder.encode(value).write(to:url,options:.atomic);message("已导出 \(url.lastPathComponent)") } catch { message(error.localizedDescription,error:true) }
    }
    func generateOfficialLink() {
        guard let puzzle = createdPuzzle else { return }
        run { self.officialLink = try await ProLink.generate(equation:puzzle.answer) }
    }
}
