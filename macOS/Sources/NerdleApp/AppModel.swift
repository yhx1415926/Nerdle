import SwiftUI
import NerdleKit
import AppKit
import UniformTypeIdentifiers

enum Destination: String, CaseIterable, Identifiable {
    case home, game, solver, assistant, benchmark, learning, statistics, help
    var id: String { rawValue }
    var title: String { ["home":"开始","game":"猜等式","solver":"机器解题","assistant":"解题辅助","benchmark":"策略比较","learning":"学习实验","statistics":"我的记录","help":"规则与设置"][rawValue]! }
    var icon: String { ["home":"square.grid.2x2","game":"square.grid.3x3","solver":"sparkles","assistant":"hand.point.up.left","benchmark":"chart.bar.xaxis","learning":"brain","statistics":"chart.xyaxis.line","help":"slider.horizontal.3"][rawValue]! }
}
struct PlayStatistics: Codable {
    var completed: [UUID] = []
    var won = 0
    var streak = 0
    var best = 0
    var hints = 0
    var distribution = [Int](repeating:0,count:7)
}
enum EditorMode: String, Identifiable { case custom, share;var id: String { rawValue } }

@MainActor final class AppModel: ObservableObject {
    let engine = NerdleEngine()
    @Published var destination: Destination = .home
    @Published var busy = false
    @Published var note = ""
    @Published var noteIsError = false
    @Published var game: GameSession?
    @Published var input = "" { didSet { defaults.set(input,forKey:"draft") } }
    @Published var hint: String?
    @Published var assets: [Int:AssetStatus] = [:]
    @Published var length = 10
    @Published var difficulty: PuzzleDifficulty = .any
    @Published var strategy: Strategy = .expected
    @Published var commutative = true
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
    @Published var learningLength = 8
    var operation: Task<Void,Never>?
    var playback: Task<Void,Never>?
    var benchTask: Task<Void,Never>?
    private let defaults: UserDefaults
    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        if defaults.object(forKey:"commutative") != nil { commutative = defaults.bool(forKey:"commutative") }
        if defaults.object(forKey:"animations") != nil { useAnimations = defaults.bool(forKey:"animations") }
        strategy = defaults.object(forKey:"strategy") == nil ? .expected : Strategy(rawValue:defaults.integer(forKey:"strategy")) ?? .expected
        if let data = defaults.data(forKey:"game"),let restored = try? JSONDecoder().decode(GameSession.self,from:data) { game = restored }
        if let game, game.status == .playing { input = String((defaults.string(forKey:"draft") ?? "").prefix(game.puzzle.length)) }
        if let data = defaults.data(forKey:"stats"),let restored = try? JSONDecoder().decode(PlayStatistics.self,from:data) { stats = restored }
    }
    func saveSettings() { defaults.set(commutative,forKey:"commutative");defaults.set(strategy.rawValue,forKey:"strategy");defaults.set(useAnimations,forKey:"animations") }
    func saveGame() { defaults.set(try? JSONEncoder().encode(game),forKey:"game") }
    func message(_ text: String, error: Bool = false) { note = text;noteIsError = error }
    func run(_ action: @escaping @MainActor () async throws -> Void) {
        guard !busy else { return };busy = true;note = ""
        operation = Task { defer { busy = false };do { try await action() } catch is CancellationError {} catch { message(error.localizedDescription,error:true) } }
    }
    func warm() { run { self.assets[10] = try await self.engine.status(10);self.assets[8] = try await self.engine.status(8) } }
    func available(_ strategy: Strategy, length: Int? = nil) -> Bool {
        let length = length ?? self.length
        return strategy == .value ? assets[length]?.value ?? false : strategy == .policy ? assets[length]?.policy ?? false : true
    }
    func start(daily: Bool = false, length: Int? = nil, difficulty: PuzzleDifficulty? = nil) {
        let size = length ?? self.length;let level = difficulty ?? self.difficulty
        run { let puzzle: Puzzle
            if daily { puzzle = try await self.engine.daily(length:size,commutative:self.commutative) } else { puzzle = try await self.engine.random(length:size,difficulty:level,commutative:self.commutative) };self.play(puzzle) }
    }
    func play(_ puzzle: Puzzle) { game = GameSession(puzzle:puzzle);input = "";hint = nil;createdPuzzle = nil;officialLink = nil;destination = .game;note = "";saveGame() }
    func openEditor(_ mode: EditorMode) { note = "";editorText = "";editorError = "";createdPuzzle = nil;officialLink = nil;editor = mode }
    func createPuzzle() {
        let text = editorText, mode = editor
        run { do { let p: Puzzle
            if mode == .share { p = try await self.engine.imported(text,commutative:self.commutative) } else { p = try await self.engine.custom(text,commutative:self.commutative) }
            if mode == .share { self.editor = nil;self.play(p) } else { self.createdPuzzle = p;self.editorError = "" }
        } catch { self.editorError = error.localizedDescription } }
    }
    func key(_ text: String) {
        guard !busy,let game,game.status == .playing else { return }
        if text == "delete" { if !input.isEmpty { input.removeLast() };note = "";return }
        if text == "enter" { submit();return }
        for c in text { let mapped: Character = c == "×" || c == "x" || c == "X" ? "*" : c == "÷" || c == ":" ? "/" : c == "−" ? "-" : c
            if "0123456789+-*/=".contains(mapped),input.count < game.puzzle.length { input.append(mapped);note = "" }
        }
    }
    func submit() {
        guard let game else { return };let text = input
        run { let updated = try await self.engine.submit(game,equation:text)
            withAnimation(self.useAnimations ? .easeInOut(duration:0.25):nil) { self.game = updated;self.input = "";self.hint = nil }
            self.saveGame();self.record(updated)
        }
    }
    func record(_ game: GameSession) {
        guard game.status != .playing,!stats.completed.contains(game.puzzle.id) else { return }
        stats.completed.append(game.puzzle.id)
        if game.usedHint { stats.hints += 1 }
        if game.status == .won { stats.won += 1;stats.streak += 1;stats.best = max(stats.best,stats.streak);stats.distribution[min(6,game.rows.count)] += 1 } else { stats.streak = 0 }
        defaults.set(try? JSONEncoder().encode(stats),forKey:"stats")
    }
    func requestHint() {
        guard var game,game.status == .playing else { return };let selected = available(strategy,length:game.puzzle.length) ? strategy : .expected
        run { let text = try await self.engine.hint(game,strategy:selected);game.usedHint = true;self.game = game;self.hint = text;self.saveGame() }
    }
    func useHint() { if let hint { input = hint;self.hint = nil } }
    func copy(_ text: String) { NSPasteboard.general.clearContents();NSPasteboard.general.setString(text,forType:.string);message("已复制") }
    func scoreText() -> String {
        guard let game else { return "" }
        return "Nerdle \(game.puzzle.length) · \(game.status == .won ? String(game.rows.count):"X")/6\(game.usedHint ? " · 使用提示":"")\n" + game.rows.map { $0.colors.map { ["⬜","🟪","🟩"][$0] }.joined() }.joined(separator:"\n") + "\n" + game.puzzle.shareCode
    }
    func startDemo(puzzle: Puzzle? = nil) {
        stopPlayback();let old = demo?.token
        run { if let old { await self.engine.close(old) }
            let p: Puzzle
            if let puzzle { p = puzzle } else { p = try await self.engine.random(length:self.length,commutative:self.commutative) }
            self.assets[p.length] = try await self.engine.status(p.length)
            self.demo = try await self.engine.demo(puzzle:p,strategy:self.strategy);self.demoSelected = 0;self.destination = .solver;self.reveal = false
        }
    }
    func stepDemo() {
        guard let demo,!demo.done else { return }
        run { let updated = try await self.engine.step(token:demo.token);self.demo = updated;self.demoSelected = max(0,updated.moves.count-1) }
    }
    func togglePlayback() {
        if autoplay { stopPlayback();return };guard let token = demo?.token,!busy else { return };autoplay = true
        playback = Task { defer { autoplay = false };do {
            while !Task.isCancelled,let current = demo,!current.done,current.token == token {
                busy = true;let updated = try await engine.step(token:token);busy = false;demo = updated;demoSelected = max(0,updated.moves.count-1)
                try await Task.sleep(nanoseconds:850_000_000)
            }
        } catch is CancellationError { busy = false } catch { busy = false;message(error.localizedDescription,error:true) } }
    }
    func stopPlayback() { playback?.cancel();playback = nil;autoplay = false }
    func startAssistant() {
        let old = assistant?.token
        run { if let old { await self.engine.close(old) };self.assets[self.length] = try await self.engine.status(self.length)
            let s = try await self.engine.assistant(length:self.length,strategy:self.strategy,commutative:self.commutative)
            self.assistant = s;self.assistInput = s.recommended ?? "";self.assistColors = Array(repeating:0,count:s.length);self.assistEditing = false;self.assistCursor = 0;self.destination = .assistant
        }
    }
    func editAssist() {
        guard let assistant else { return }
        do { _ = try NerdleEngine.symbols(assistInput,length:assistant.length);assistEditing = true;assistCursor = 0;assistColors = Array(repeating:0,count:assistant.length);note = "" }
        catch { message(error.localizedDescription,error:true) }
    }
    func color(_ value: Int) { guard assistCursor < assistColors.count else { return };assistColors[assistCursor] = value;assistCursor = min(assistCursor+1,assistColors.count-1) }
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
        guard !benchmarkRunning,!busy else { return };benchmarkRunning = true;benchmark = [];benchmarkProgress = 0;benchmarkLabel = "正在准备…"
        let length = length,count = benchmarkSample,commutative = commutative,strategies = Strategy.allCases.filter { benchmarkStrategies.contains($0) && available($0) }
        let receiver = self
        benchTask = Task { defer { benchmarkRunning = false };do {
            benchmark = try await engine.benchmark(length:length,count:count,strategies:strategies,commutative:commutative) { progress in await receiver.receive(progress) };benchmarkLabel = "比较完成"
        } catch is CancellationError { benchmarkLabel = "已停止，已完成的结果保留" } catch { message(error.localizedDescription,error:true) } }
    }
    func receive(_ progress: BenchmarkProgress) { benchmark = progress.results;benchmarkProgress = Double(progress.finished)/Double(progress.total);benchmarkLabel = "\(progress.strategy.code) \(progress.strategy.title) · \(progress.finished)/\(progress.total)" }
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
