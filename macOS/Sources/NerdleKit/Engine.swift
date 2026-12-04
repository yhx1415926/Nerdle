import Foundation
import CNerdle

/// C 资源只读；缓存字典只在 NerdleEngine actor 里读写，后台计算只用 freshSolver/text。
private final class Assets: @unchecked Sendable {
    let dictionary: OpaquePointer
    let length: Int
    let book: OpaquePointer?
    let value: OpaquePointer?
    let policy: OpaquePointer?
    let curve: UnsafeMutablePointer<nb_curve>?
    /// 空盘面的结果与答案无关，只算一次：键为 "策略-交换律"。
    var initialAdvice: [String:[Suggestion]] = [:]
    var rootPick: [String:UInt32] = [:]
    /// 空盘面某一手的统计与反馈分组，键为 "猜测-交换律"。
    var rootEval: [String:nb_guess_stats] = [:]
    var rootBuckets: [String:[(offset: Int, element: UInt32)]] = [:]
    static func key(_ strategy: Strategy, _ commutative: Bool) -> String { "\(strategy.rawValue)-\(commutative)" }
    init(length: Int, data: URL) throws {
        guard (5...10).contains(length), let d = nb_dict_build(Int32(length),0,2) else { throw NerdleError("无法准备这个长度的题库") }
        self.length = length; dictionary = d
        book = nb_book_load(data.appendingPathComponent("book\(length).bin").path,d)
        func model(_ name: String, _ count: Int32) -> OpaquePointer? {
            guard let p = nb_mlp_load(data.appendingPathComponent("\(name)\(length).bin").path) else { return nil }
            guard nb_mlp_inputs(p) == count else { nb_mlp_free(p); return nil }; return p
        }
        value = model("value",48); policy = model("policy",12)
        let c = UnsafeMutablePointer<nb_curve>.allocate(capacity:1); c.initialize(to:nb_curve())
        if nb_curve_load(c,data.appendingPathComponent("curve\(length).txt").path) == NB_OK { curve = c }
        else { c.deinitialize(count:1); c.deallocate(); curve = nil }
    }
    deinit { nb_book_free(book); nb_mlp_free(value); nb_mlp_free(policy); if let c = curve { c.deinitialize(count:1);c.deallocate() }; nb_dict_free(dictionary) }
    func text(_ id: UInt32) -> String { guard let p = nb_dict_syms(dictionary,id) else { return "" }; return String(bytes:(0..<length).map { UInt8(bitPattern:nb_char_from_sym(Int32(p[$0]))) },encoding:.utf8) ?? "" }
    func opts(_ strategy: Strategy, _ commutative: Bool, bookMoves: Bool = true) -> nb_solver_opts {
        var o = nb_solver_opts(); nb_solver_opts_default(&o,Int32(length));o.threads = 2
        o.commutative = commutative ? 1:0;o.book = book;o.value = value;o.policy = policy;o.curve = curve.map { UnsafePointer($0) }
        o.book_moves = bookMoves && [.expected,.lookahead,.value,.policy].contains(strategy) ? 1:0
        if strategy == .policy { o.top_k = 12 }; return o
    }
    /// 不读缓存，可以在后台线程调用。
    func freshSolver(_ strategy: Strategy, _ commutative: Bool, bookMoves: Bool = true) throws -> OpaquePointer {
        if strategy == .value && value == nil { throw NerdleError("这个长度还没有价值网络，请选择 E4 或切换至 8 格。") }
        if strategy == .policy && policy == nil { throw NerdleError("这个长度还没有策略网络，请选择 E4 或切换至 8 格。") }
        var o = opts(strategy,commutative,bookMoves:bookMoves)
        guard let p = nb_solver_new(dictionary,nb_strategy(rawValue:UInt32(strategy.rawValue)),&o) else { throw NerdleError("无法创建求解会话") }
        return p
    }
    /// 已经算过空盘面第一手时直接装上，choose 不再整轮计算。只在 actor 里调用。
    func solver(_ strategy: Strategy, _ commutative: Bool, bookMoves: Bool = true) throws -> OpaquePointer {
        let p = try freshSolver(strategy,commutative,bookMoves:bookMoves)
        if bookMoves,strategy != .random,let root = rootPick[Self.key(strategy,commutative)] { nb_solver_set_root(p,root) }
        return p
    }
    /// 空盘面第一手要不要整轮计算：走开局库的策略瞬间可得，其余策略要几秒。
    func rootIsSlow(_ strategy: Strategy) -> Bool { strategy != .random && !(book != nil && [.expected,.lookahead,.value,.policy].contains(strategy)) }
    /// 策略的下一手；空盘面第一次算出后记下，之后新建的会话直接复用。
    func choose(_ solver: OpaquePointer, _ strategy: Strategy, _ commutative: Bool) -> UInt32 {
        let root = nb_solver_rows(solver) == 0 && strategy != .random
        let pick = nb_solver_choose(solver)
        if root && pick != UInt32.max { rootPick[Self.key(strategy,commutative)] = pick }
        return pick
    }
}
private final class SolverSession {
    let assets: Assets
    let strategy: Strategy
    let commutative: Bool
    var solver: OpaquePointer
    var rows: [FeedbackRow] = []
    var solved = false
    var demo: DemoSnapshot?
    init(_ assets: Assets, _ strategy: Strategy, _ commutative: Bool) throws {
        self.assets = assets;self.strategy = strategy;self.commutative = commutative
        solver = try assets.solver(strategy,commutative)
    }
    deinit { nb_solver_free(solver) }
    func rebuild() throws {
        let replacement = try assets.solver(strategy,commutative)
        for row in rows { let symbols = try NerdleEngine.symbols(row.equation,length:assets.length);let code = NerdleEngine.feedbackCode(row.colors);symbols.withUnsafeBufferPointer { _ = nb_solver_apply_syms(replacement,$0.baseAddress,code) } }
        nb_solver_free(solver);solver = replacement
    }
}

public actor NerdleEngine {
    public static func dataDirectory() -> URL {
        if let path = ProcessInfo.processInfo.environment["NERDLE_DATA"] { return URL(fileURLWithPath:path) }
        let bundled = Bundle.main.bundleURL.appendingPathComponent("Contents/Resources/Data")
        if FileManager.default.fileExists(atPath:bundled.appendingPathComponent("README.md").path) { return bundled }
        let source = URL(fileURLWithPath:#filePath).deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
        return source.appendingPathComponent("core/data")
    }
    private let data: URL
    private var dictionaries: [Int:Assets] = [:]
    private var sessions: [UUID:SolverSession] = [:]
    /// 正在后台计算的空盘面结果，键为 "长度-策略-交换律"；同一项只算一次，大家一起等。
    private var pickTasks: [String:Task<UInt32,Error>] = [:]
    private var adviceTasks: [String:Task<[Suggestion],Error>] = [:]
    public init(data: URL = NerdleEngine.dataDirectory()) { self.data = data }
    private func assets(_ length: Int) throws -> Assets {
        try Task.checkCancellation()
        if let a = dictionaries[length] { return a };let a = try Assets(length:length,data:data);dictionaries[length] = a;return a
    }
    public func status(_ length: Int) throws -> AssetStatus {
        let a = try assets(length);return AssetStatus(length:length,equations:Int(nb_dict_size(a.dictionary)),classes:Int(nb_dict_class_count(a.dictionary)),book:a.book != nil,value:a.value != nil,policy:a.policy != nil,curve:a.curve != nil)
    }
    public static func symbols(_ text: String, length: Int? = nil) throws -> [UInt8] {
        var result = [UInt8](repeating:0,count:10)
        let n = result.withUnsafeMutableBufferPointer { nb_parse_syms(text,$0.baseAddress,10) }
        guard n >= 5 && n <= 10, length == nil || Int(n) == length else { throw NerdleError(length.map { "需要 \($0) 个字符的等式。" } ?? "请输入 5–10 个字符的等式。") }
        result = Array(result.prefix(Int(n)))
        let error = result.withUnsafeBufferPointer { nb_check($0.baseAddress,n,0,nil,nil) }
        guard error == NB_OK else { throw NerdleError(String(cString:nb_strerror(error))) };return result
    }
    public static func ascii(_ symbols: [UInt8]) -> String { String(bytes:symbols.map { UInt8(bitPattern:nb_char_from_sym(Int32($0))) },encoding:.utf8)! }
    public static func feedbackCode(_ colors: [Int]) -> nb_fb { var power = 1, result = 0;for c in colors { result += c*power;power *= 3 };return nb_fb(result) }
    private static func colors(_ code: nb_fb, length: Int) -> [Int] { var n = Int(code);return (0..<length).map { _ in defer { n /= 3 };return n%3 } }
    private func puzzle(_ a: Assets, _ answer: UInt32, _ title: String, _ commutative: Bool, _ difficulty: PuzzleDifficulty = .any) -> Puzzle {
        let text = a.text(answer);var code = [CChar](repeating:0,count:16)
        _ = nb_share_encode(nb_dict_syms(a.dictionary,answer),Int32(a.length),&code)
        return Puzzle(answer:text,length:a.length,title:title,shareCode:String(cString:code),difficulty:difficulty,commutative:commutative)
    }
    public func random(length: Int = 10, difficulty: PuzzleDifficulty = .any, commutative: Bool = true, seed: UInt64? = nil) throws -> Puzzle {
        let a = try assets(length);var rng = seed ?? UInt64.random(in:1...UInt64.max)
        return puzzle(a,nb_pick_random(a.dictionary,&rng,Int32(difficulty.rawValue)),difficulty == .any ? "随机一题" : "\(difficulty.title)挑战",commutative,difficulty)
    }
    public func daily(length: Int = 10, date: Date = Date(), commutative: Bool = true) throws -> Puzzle {
        let a = try assets(length);let c = Calendar(identifier:.gregorian).dateComponents([.year,.month,.day],from:date)
        return puzzle(a,nb_pick_daily(a.dictionary,Int32(c.year!),Int32(c.month!),Int32(c.day!)),"每日一题 · \(c.month!)/\(c.day!)",commutative)
    }
    public func custom(_ equation: String, commutative: Bool = true) throws -> Puzzle {
        let s = try Self.symbols(equation);let a = try assets(s.count)
        let index = s.withUnsafeBufferPointer { nb_dict_find(a.dictionary,$0.baseAddress) }
        guard index >= 0 else { throw NerdleError("等式不在本地题库中") };return puzzle(a,UInt32(index),"自定义题",commutative)
    }
    public func imported(_ code: String, commutative: Bool = true) throws -> Puzzle {
        var s = [UInt8](repeating:0,count:10);var n: Int32 = 0
        let error = nb_share_decode(code.trimmingCharacters(in:.whitespacesAndNewlines),&s,&n)
        guard error == NB_OK else { throw NerdleError("题码无效或校验未通过。") };return try custom(Self.ascii(Array(s.prefix(Int(n)))),commutative:commutative)
    }
    private static func normalizedPuzzle(_ puzzle: Puzzle) throws -> Puzzle {
        guard (5...10).contains(puzzle.length) else { throw NerdleError("题目长度无效，请重新开始。") }
        let answer = try symbols(puzzle.answer,length:puzzle.length)
        var normalized = puzzle
        normalized.answer = ascii(answer)
        var code = [CChar](repeating:0,count:16)
        _ = answer.withUnsafeBufferPointer { nb_share_encode($0.baseAddress,Int32(answer.count),&code) }
        normalized.shareCode = String(cString:code)
        return normalized
    }
    private static func replay(_ game: GameSession) throws -> (GameSession,nb_game) {
        var restored = game
        restored.puzzle = try normalizedPuzzle(game.puzzle)
        guard game.rows.count <= Int(NB_DEFAULT_ROWS) else { throw NerdleError("对局记录超过允许的步数，请重新开始。") }
        let answer = try symbols(restored.puzzle.answer,length:restored.puzzle.length)
        var config = nb_game_config()
        nb_game_config_default(&config,Int32(answer.count))
        config.commutative = restored.puzzle.commutative ? 1:0
        var native = nb_game()
        let started = answer.withUnsafeBufferPointer { nb_game_start(&native,&config,$0.baseAddress) }
        guard started == NB_OK else { throw NerdleError("无法恢复这道题。") }
        restored.rows = []
        for row in game.rows {
            let guess = try symbols(row.equation,length:answer.count)
            var feedback: nb_fb = 0
            let error = guess.withUnsafeBufferPointer { nb_game_guess(&native,$0.baseAddress,&feedback) }
            guard error == NB_OK else { throw NerdleError("对局记录包含结束后的猜测，请重新开始。") }
            var normalized = row
            normalized.equation = ascii(guess)
            normalized.colors = colors(feedback,length:answer.count)
            restored.rows.append(normalized)
        }
        restored.status = native.state == NB_WON ? .won : native.state == NB_LOST ? .lost : .playing
        restored.equivalentWin = native.won_commutative != 0
        return (restored,native)
    }
    /// Validate persisted input before crossing the C boundary; derive feedback and state again.
    /// This does not construct a dictionary and is safe to use during synchronous app startup.
    public static func restored(_ game: GameSession) throws -> GameSession { try replay(game).0 }
    public func submit(_ game: GameSession, equation: String) throws -> GameSession {
        var (updated,native) = try Self.replay(game)
        guard updated.status == .playing else { throw NerdleError("本局已结束。") }
        let s = try Self.symbols(equation,length:updated.puzzle.length)
        var feedback: nb_fb = 0
        let error = s.withUnsafeBufferPointer { nb_game_guess(&native,$0.baseAddress,&feedback) }
        guard error == NB_OK else { throw NerdleError(String(cString:nb_strerror(error))) }
        updated.rows.append(FeedbackRow(equation:Self.ascii(s),colors:Self.colors(feedback,length:s.count)))
        updated.status = native.state == NB_WON ? .won : native.state == NB_LOST ? .lost : .playing
        updated.equivalentWin = native.won_commutative != 0;return updated
    }
    public func hint(_ game: GameSession, strategy: Strategy) throws -> String {
        let restored = try Self.restored(game)
        guard restored.status == .playing else { throw NerdleError("本局已结束。") }
        let a = try assets(restored.puzzle.length);let solver = try a.solver(strategy,restored.puzzle.commutative);defer { nb_solver_free(solver) }
        for row in restored.rows { let s = try Self.symbols(row.equation,length:a.length);_ = s.withUnsafeBufferPointer { nb_solver_apply_syms(solver,$0.baseAddress,Self.feedbackCode(row.colors)) } }
        let pick = a.choose(solver,strategy,restored.puzzle.commutative);guard pick != UInt32.max else { throw NerdleError("没有可用建议。") };return a.text(pick)
    }
    /// Recommend the next guess for an externally observed board (e.g. the official website).
    public func advise(length: Int, rows: [FeedbackRow], strategy: Strategy, commutative: Bool) throws -> (guess: String, candidates: Int, entropy: Double) {
        let a = try assets(length);let solver = try a.solver(strategy,commutative);defer { nb_solver_free(solver) }
        for row in rows {
            var s = [UInt8](repeating:0,count:10)
            let n = s.withUnsafeMutableBufferPointer { nb_parse_syms(row.equation,$0.baseAddress,10) }
            guard Int(n) == length,row.colors.count == length else { throw NerdleError("网页上的等式无法识别：\(row.equation)") }
            _ = s.withUnsafeBufferPointer { nb_solver_apply_syms(solver,$0.baseAddress,Self.feedbackCode(row.colors)) }
        }
        var pointer: UnsafePointer<UInt32>?
        let count = Int(nb_solver_candidates(solver,&pointer))
        guard count > 0 else { throw NerdleError("本地题库里没有与网页反馈一致的等式：这个模式的规则可能与本地规则不同。") }
        let pick = a.choose(solver,strategy,commutative)
        guard pick != UInt32.max else { throw NerdleError("没有可用建议。") }
        return (a.text(pick),count,nb_solver_eval(solver,pick).entropy)
    }
    private func suggestions(_ session: SolverSession) -> [Suggestion] {
        let root = nb_solver_rows(session.solver) == 0 && session.strategy != .random
        let key = Assets.key(session.strategy,session.commutative)
        if root, let cached = session.assets.initialAdvice[key] { return cached }
        let result = Self.rawSuggestions(session.solver,session.assets)
        if root { session.assets.initialAdvice[key] = result };return result
    }
    private func rootPick(_ a: Assets, _ strategy: Strategy, _ commutative: Bool) async throws -> UInt32 {
        let key = Assets.key(strategy,commutative)
        if let pick = a.rootPick[key] { return pick }
        let id = "\(a.length)-\(key)"
        let task = pickTasks[id] ?? Task.detached(priority:.userInitiated) {
            let solver = try a.freshSolver(strategy,commutative);defer { nb_solver_free(solver) }
            return nb_solver_choose(solver)
        }
        pickTasks[id] = task
        defer { pickTasks[id] = nil }
        let pick = try await task.value
        if pick != UInt32.max { a.rootPick[key] = pick }
        return pick
    }
    private func rootAdvice(_ a: Assets, _ strategy: Strategy, _ commutative: Bool) async throws -> [Suggestion] {
        let key = Assets.key(strategy,commutative)
        if let cached = a.initialAdvice[key] { return cached }
        let id = "\(a.length)-\(key)"
        let task = adviceTasks[id] ?? Task.detached(priority:.userInitiated) { try Self.backgroundAdvice(a,strategy,commutative,rows:[]) }
        adviceTasks[id] = task
        defer { adviceTasks[id] = nil }
        let list = try await task.value
        a.initialAdvice[key] = list
        return list
    }
    /// 在新求解器上重放已有反馈再给建议，不碰会话本身，可以放到后台线程。
    private nonisolated static func backgroundAdvice(_ a: Assets, _ strategy: Strategy, _ commutative: Bool, rows: [FeedbackRow]) throws -> [Suggestion] {
        let solver = try a.freshSolver(strategy,commutative);defer { nb_solver_free(solver) }
        for row in rows {
            let s = try symbols(row.equation,length:a.length)
            _ = s.withUnsafeBufferPointer { nb_solver_apply_syms(solver,$0.baseAddress,feedbackCode(row.colors)) }
        }
        return rawSuggestions(solver,a)
    }
    /// 在后台算好当前设置下空盘面的第一手和建议，用户点开时多半已经就绪。
    public func prewarm(length: Int, strategy: Strategy, commutative: Bool) async {
        guard let a = try? assets(length) else { return }
        if strategy == .value && a.value == nil || strategy == .policy && a.policy == nil { return }
        if strategy == .random { return }
        var known: UInt32? = nil
        if a.rootIsSlow(strategy) { known = try? await rootPick(a,strategy,commutative);if known == nil { return } }
        // 第一手的统计和反馈分组也与答案无关，先算好（各约 35 ms），点开时只剩过滤候选这一步
        if let (pick,stats,buckets) = try? await Task.detached(priority:.utility,operation:{ () throws -> (UInt32,nb_guess_stats,[(offset: Int, element: UInt32)]) in
            let solver = try a.freshSolver(strategy,commutative);defer { nb_solver_free(solver) }
            if let known { nb_solver_set_root(solver,known) }
            let pick = nb_solver_choose(solver)
            guard pick != UInt32.max else { throw NerdleError("没有一致候选。") }
            var pointer: UnsafePointer<UInt32>?;let n = nb_solver_candidates(solver,&pointer)
            return (pick,nb_solver_eval(solver,pick),Self.sortedBuckets(a,pick,pointer,n,commutative))
        }).value {
            let key = "\(pick)-\(commutative)"
            if a.rootEval[key] == nil { a.rootEval[key] = stats }
            if a.rootBuckets[key] == nil { a.rootBuckets[key] = buckets }
        }
        _ = try? await rootAdvice(a,strategy,commutative)
    }
    private nonisolated static func sortedBuckets(_ a: Assets, _ pick: UInt32, _ cands: UnsafePointer<UInt32>?, _ n: UInt32, _ commutative: Bool) -> [(offset: Int, element: UInt32)] {
        var hist = [UInt32](repeating:0,count:Int(nb_pow3(Int32(a.length))))
        _ = hist.withUnsafeMutableBufferPointer { nb_partition(a.dictionary,pick,cands,n,commutative ? 1:0,$0.baseAddress) }
        return hist.enumerated().filter { $0.element > 0 }.map { (offset:$0.offset,element:$0.element) }.sorted { $0.element == $1.element ? $0.offset < $1.offset : $0.element > $1.element }
    }
    /// 第 move 步当时的建议（按从 1 开始的步号）。演示先显示这一步，再在后台补上建议。
    public func demoSuggestions(token: UUID, move: Int) async throws -> [Suggestion]? {
        guard let s = sessions[token],let demo = s.demo,demo.moves.indices.contains(move-1) else { return nil }
        if demo.moves[move-1].suggestionsReady { return demo.moves[move-1].suggestions }
        let a = s.assets,strategy = s.strategy,commutative = s.commutative
        let list: [Suggestion]
        if move == 1 && strategy != .random { list = try await rootAdvice(a,strategy,commutative) }
        else {
            let rows = demo.moves.prefix(move-1).map(\.row)
            list = try await Task.detached(priority:.userInitiated) { try Self.backgroundAdvice(a,strategy,commutative,rows:rows) }.value
        }
        if let current = sessions[token],var d = current.demo,d.moves.indices.contains(move-1) {
            d.moves[move-1].suggestions = list;d.moves[move-1].suggestionsReady = true;current.demo = d
        }
        return list
    }
    private static func rawSuggestions(_ solver: OpaquePointer, _ a: Assets) -> [Suggestion] {
        var raw = [nb_suggestion](repeating:nb_suggestion(),count:6)
        let n = raw.withUnsafeMutableBufferPointer { nb_solver_suggest(solver,$0.baseAddress,6) }
        return raw.prefix(Int(n)).map { Suggestion(equation:a.text($0.guess),entropy:$0.stats.entropy,pWin:$0.stats.p_win,expected:$0.stats.expected_guesses,candidate:$0.is_candidate != 0) }
    }

    private func snapshot(_ token: UUID, _ s: SolverSession) -> SessionSnapshot {
        var pointer: UnsafePointer<UInt32>?
        let count = nb_solver_candidates(s.solver,&pointer)
        let pick = s.solved ? UInt32.max : s.assets.choose(s.solver,s.strategy,s.commutative)
        let sample = (0..<min(Int(count),12)).map { s.assets.text(pointer![$0]) }
        return SessionSnapshot(token:token,length:s.assets.length,rows:s.rows,candidates:Int(count),recommended:pick == UInt32.max ? nil : s.assets.text(pick),suggestions:s.solved ? [] : suggestions(s),sample:sample,solved:s.solved,commutative:s.commutative)
    }
    public func close(_ token: UUID) { sessions.removeValue(forKey:token) }
    public func assistant(length: Int, strategy: Strategy, commutative: Bool) throws -> SessionSnapshot {
        let token = UUID();let session = try SolverSession(assets(length),strategy,commutative);sessions[token] = session;return snapshot(token,session)
    }
    public func feedback(token: UUID, equation: String, colors: [Int]) throws -> SessionSnapshot {
        guard let s = sessions[token], !s.solved, s.rows.count < 10 else { throw NerdleError("请开始新的辅助记录。") }
        let symbols = try Self.symbols(equation,length:s.assets.length)
        guard colors.count == symbols.count && colors.allSatisfy({ (0...2).contains($0) }) else { throw NerdleError("请为每个字符标记一种颜色。") }
        let remaining = symbols.withUnsafeBufferPointer { nb_solver_apply_syms(s.solver,$0.baseAddress,Self.feedbackCode(colors)) }
        guard remaining > 0 else { try s.rebuild();throw NerdleError("反馈与已有记录矛盾。尚未提交，请检查颜色或修改等式。") }
        s.rows.append(FeedbackRow(equation:Self.ascii(symbols),colors:colors));s.solved = colors.allSatisfy { $0 == 2 };return snapshot(token,s)
    }
    public func undo(token: UUID) throws -> (SessionSnapshot,FeedbackRow?) {
        guard let s = sessions[token] else { throw NerdleError("会话已结束。") };let removed = s.rows.popLast();s.solved = false;try s.rebuild();return (snapshot(token,s),removed)
    }
    public func demo(puzzle: Puzzle, strategy: Strategy) throws -> DemoSnapshot {
        let puzzle = try Self.normalizedPuzzle(puzzle)
        let a = try assets(puzzle.length)
        let answer = try Self.symbols(puzzle.answer,length:puzzle.length)
        guard answer.withUnsafeBufferPointer({ nb_dict_find(a.dictionary,$0.baseAddress) }) >= 0 else { throw NerdleError("等式不在本地题库中") }
        let token = UUID();let s = try SolverSession(a,strategy,puzzle.commutative)
        let snapshot = DemoSnapshot(token:token,puzzle:puzzle,strategy:strategy,moves:[],done:false,won:false);s.demo = snapshot;sessions[token] = s;return snapshot
    }
    public func step(token: UUID) async throws -> DemoSnapshot {
        try Task.checkCancellation()
        guard let first = sessions[token],first.demo?.done == false else {
            if let d = sessions[token]?.demo { return d };throw NerdleError("演示已结束。")
        }
        let start = Date()
        // 空盘面第一手如果要整轮计算，在后台算（或等已经开始的预热），不卡住界面
        if nb_solver_rows(first.solver) == 0 && first.assets.rootIsSlow(first.strategy) {
            let pick = try await rootPick(first.assets,first.strategy,first.commutative)
            if pick != UInt32.max { nb_solver_set_root(first.solver,pick) }
        }
        guard let s = sessions[token], var demo = s.demo else { throw NerdleError("演示已结束。") }
        if demo.done { return demo }
        let a = s.assets;var pointer: UnsafePointer<UInt32>?;let before = nb_solver_candidates(s.solver,&pointer)
        let root = nb_solver_rows(s.solver) == 0;let pick = a.choose(s.solver,s.strategy,s.commutative)
        guard pick != UInt32.max else { throw NerdleError("没有一致候选。") }
        let rootKey = "\(pick)-\(s.commutative)"
        let stats: nb_guess_stats
        if root,let cached = a.rootEval[rootKey] { stats = cached } else { stats = nb_solver_eval(s.solver,pick);if root { a.rootEval[rootKey] = stats } }
        // 建议列表不在这里算：先把这一步显示出来，界面再调用 demoSuggestions 补上
        let ranked = root && s.strategy != .random ? a.initialAdvice[Assets.key(s.strategy,s.commutative)] : nil
        let answerSymbols = try Self.symbols(demo.puzzle.answer,length:a.length)
        let answer = answerSymbols.withUnsafeBufferPointer { nb_dict_find(a.dictionary,$0.baseAddress) }
        guard answer >= 0 else { throw NerdleError("等式不在本地题库中") }
        let won = pick == UInt32(answer) || (s.commutative && nb_dict_class(a.dictionary,pick) == nb_dict_class(a.dictionary,UInt32(answer)))
        let fb = answerSymbols.withUnsafeBufferPointer { nb_feedback(nb_dict_syms(a.dictionary,pick),$0.baseAddress,Int32(a.length)) }
        let bucketCode = won ? nb_fb_win(Int32(a.length)) : fb
        let allBuckets: [(offset: Int, element: UInt32)]
        if root,let cached = a.rootBuckets[rootKey] { allBuckets = cached } else {
            allBuckets = Self.sortedBuckets(a,pick,pointer,before,s.commutative)
            if root { a.rootBuckets[rootKey] = allBuckets }
        }
        let visible = min(60,allBuckets.count)
        var ranks = visible <= 1 ? [0] : (0..<visible).map { $0*(allBuckets.count-1)/(visible-1) }
        if let rank = allBuckets.firstIndex(where:{$0.offset == Int(bucketCode)}),!ranks.contains(rank),let nearest = ranks.indices.min(by:{ abs(ranks[$0]-rank) < abs(ranks[$1]-rank) }) { ranks[nearest] = rank;ranks.sort() }
        let buckets = ranks.map { rank in let item = allBuckets[rank];return Bucket(id:item.offset,size:Int(item.element),actual:item.offset == Int(bucketCode)) }
        let after = won ? 1 : Int(nb_solver_apply(s.solver,pick,fb))
        let move = DemoMove(id:demo.moves.count+1,row:FeedbackRow(equation:a.text(pick),colors:Self.colors(fb,length:a.length)),before:Int(before),after:after,information:stats.entropy,actualInformation:log2(Double(before)/Double(max(1,after))),pWin:stats.p_win,expected:stats.expected_guesses,milliseconds:Date().timeIntervalSince(start)*1000,buckets:buckets,suggestions:ranked ?? [],suggestionsReady:ranked != nil)
        demo.moves.append(move);demo.won = won;demo.done = won || demo.moves.count >= 6;s.demo = demo;return demo
    }
    public func benchmark(length: Int, count: Int, strategies: [Strategy], commutative: Bool, progress: @escaping @Sendable (BenchmarkProgress) async -> Void) async throws -> [BenchmarkResult] {
        let a = try assets(length);let total = min(max(count,1),Int(nb_dict_size(a.dictionary)))
        var rng: UInt64 = 2026;var ids = Set<UInt32>();var answers: [UInt32] = []
        while answers.count < total { let candidate = nb_rand_below(&rng,nb_dict_size(a.dictionary));if ids.insert(candidate).inserted { answers.append(candidate) } }
        var results: [BenchmarkResult] = []
        for strategy in strategies {
            try Task.checkCancellation();let solver = try a.solver(strategy,commutative);defer { nb_solver_free(solver) }
            var sum = 0,worst = 0,failures = 0,histogram = [Int](repeating:0,count:8);let start = Date()
            for (i,answer) in answers.enumerated() {
                try Task.checkCancellation();nb_solver_reset(solver);nb_solver_seed(solver,2026 ^ (UInt64(answer) &* 0x9E3779B97F4A7C15))
                var steps = 21
                for turn in 1...20 {
                    try Task.checkCancellation();let pick = nb_solver_choose(solver)
                    if pick == UInt32.max { break }
                    if pick == answer || (commutative && nb_dict_class(a.dictionary,pick) == nb_dict_class(a.dictionary,answer)) { steps = turn;break }
                    _ = nb_solver_apply(solver,pick,nb_feedback(nb_dict_syms(a.dictionary,pick),nb_dict_syms(a.dictionary,answer),Int32(length)))
                }
                sum += steps;worst = max(worst,steps);failures += steps > 6 ? 1:0;histogram[min(steps,7)] += 1
                if i%5 == 0 || i+1 == total { await progress(BenchmarkProgress(strategy:strategy,finished:i+1,total:total,results:results)) }
            }
            results.append(BenchmarkResult(strategy:strategy,games:total,average:Double(sum)/Double(total),worst:worst,failures:failures,histogram:histogram,milliseconds:Date().timeIntervalSince(start)*1000/Double(total)))
            await progress(BenchmarkProgress(strategy:strategy,finished:total,total:total,results:results))
        };return results
    }
}
