import Foundation
import CNerdle

public enum LearnAlgorithm: Int, CaseIterable, Codable, Identifiable, Sendable {
    case qlearn, reinforce, cem, ucb
    public var id: Int { rawValue }
    public var title: String { String(cString:nb_learn_algo_title(Int32(rawValue))) }
    public var code: String { ["Q", "PG", "CEM", "UCB"][rawValue] }
    public var detail: String {
        ["给每个候选猜测估一个价值，偶尔随机试探，用下一步的价值修正这一步（时序差分）。",
         "把打分变成选择概率，按整局回报加强好的选择；默认带 16 个隐层单元。",
         "不求梯度：一群权重各打几局，留下最好的几组重新拟合分布，一代代进化。",
         "不学权重：在五种打分专家间做多臂老虎机，按局面阶段记住谁更可靠。"][rawValue]
    }
}

/// Mirror of `nb_learn_config`; defaults come from the C presets.
public struct LearnerConfig: Codable, Equatable, Sendable {
    public var algorithm: LearnAlgorithm
    public var length: Int
    public var maxRows: Int
    public var commutative: Bool
    public var features: UInt32
    public var rewardWin: Float
    public var rewardStep: Float
    public var rewardLoss: Float
    public var rewardInfo: Float
    public var learningRate: Float
    public var gamma: Float
    public var epsilonStart: Float
    public var epsilonEnd: Float
    public var epsilonDecay: Int
    public var temperature: Float
    public var hidden: Int
    public var population: Int
    public var elite: Int
    public var cemSigma: Float
    public var cemGames: Int
    public var ucbC: Float
    public var actions: Int
    public var batch: Int
    public var seed: UInt64

    public static func preset(_ algorithm: LearnAlgorithm, length: Int = 8) -> LearnerConfig {
        var c = nb_learn_config()
        _ = nb_learn_preset(Int32(algorithm.rawValue), Int32(min(8, max(5, length))), &c)
        return LearnerConfig(c)
    }
    init(_ c: nb_learn_config) {
        algorithm = LearnAlgorithm(rawValue:Int(c.algo)) ?? .qlearn
        length = Int(c.len); maxRows = Int(c.max_rows); commutative = c.commutative != 0; features = c.feature_mask
        rewardWin = c.r_win; rewardStep = c.r_step; rewardLoss = c.r_loss; rewardInfo = c.r_info
        learningRate = c.lr; gamma = c.gamma; epsilonStart = c.eps_start; epsilonEnd = c.eps_end; epsilonDecay = Int(c.eps_decay)
        temperature = c.temperature; hidden = Int(c.hidden); population = Int(c.population); elite = Int(c.elite)
        cemSigma = c.cem_sigma; cemGames = Int(c.cem_games); ucbC = c.ucb_c; actions = Int(c.actions); batch = Int(c.batch); seed = c.seed
    }
    var native: nb_learn_config {
        var c = nb_learn_config()
        c.algo = Int32(algorithm.rawValue); c.len = Int32(length); c.max_rows = Int32(maxRows); c.commutative = commutative ? 1 : 0
        c.feature_mask = features; c.r_win = rewardWin; c.r_step = rewardStep; c.r_loss = rewardLoss; c.r_info = rewardInfo
        c.lr = learningRate; c.gamma = gamma; c.eps_start = epsilonStart; c.eps_end = epsilonEnd; c.eps_decay = UInt32(clamping:epsilonDecay)
        c.temperature = temperature; c.hidden = Int32(clamping:hidden); c.population = Int32(clamping:population); c.elite = Int32(clamping:elite)
        c.cem_sigma = cemSigma; c.cem_games = Int32(clamping:cemGames); c.ucb_c = ucbC; c.actions = Int32(clamping:actions); c.batch = Int32(clamping:batch); c.seed = seed
        return c
    }
    /// Clamp to the ranges the kernel accepts; nil when the configuration cannot work (e.g. no features).
    public func validated() -> LearnerConfig? {
        var c = native
        guard nb_learn_validate(&c) == NB_OK else { return nil }
        return LearnerConfig(c)
    }
    public static let featureCount = Int(NB_LEARN_FEATURES)
    public static func featureTitle(_ i: Int) -> String { nb_learn_feature_title(Int32(i)).map { String(cString:$0) } ?? "" }
    public static func expertTitle(_ i: Int) -> String { nb_learn_expert_title(Int32(i)).map { String(cString:$0) } ?? "" }
    public static var allFeatures: UInt32 { (1 << UInt32(featureCount)) - 1 }
}

public struct LearnerStats: Sendable, Equatable {
    public var episodes: Int = 0
    public var wins: Int = 0
    public var perSecond: Double = 0
    public var winRate: Double = 0
    public var averageGuesses: Double = 0
    public var averageReturn: Double = 0
    public var epsilon: Double = 0
    public var window: Int = 0
    public var running = false
    public var updates = 0
    public init() {}
}

public struct LearnPoint: Sendable, Equatable, Identifiable {
    public var id: Int { episode }
    public var episode: Int
    public var winRate: Double
    public var averageGuesses: Double
    public var averageReturn: Double
}

public struct TrainingStep: Sendable, Equatable, Identifiable {
    public var id: Int
    public var before: Int
    public var after: Int
    public var actions: Int
    public var probability: Double
    public var reward: Double
    public var explored: Bool
    public var expert: String?
}

public struct TrainingEpisode: Sendable, Equatable {
    public var episode: Int
    public var length: Int
    public var answer: String
    public var rows: [FeedbackRow]
    public var steps: [TrainingStep]
    public var won: Bool
    public var totalReturn: Double
    public init(episode: Int, length: Int, answer: String, rows: [FeedbackRow], steps: [TrainingStep], won: Bool, totalReturn: Double) {
        self.episode = episode; self.length = length; self.answer = answer; self.rows = rows; self.steps = steps; self.won = won; self.totalReturn = totalReturn
    }
}

/// Owns one `nb_learn_pool`. Every C entry point used here is thread-safe, so this class is too;
/// it is deliberately not the `NerdleEngine` actor so training never blocks solving or playing.
public final class LearningEngine: @unchecked Sendable {
    private let pool: OpaquePointer
    private let lock = NSLock()
    private var dictionaries: [Int:OpaquePointer] = [:]
    public static var processorCount: Int { Int(nb_default_threads()) }

    public init(threads: Int = 2) { pool = nb_learn_pool_new(Int32(threads)) }
    deinit {
        nb_learn_pool_free(pool)
        for d in dictionaries.values { nb_dict_free(d) }
    }
    public var threads: Int { Int(nb_learn_pool_threads(pool)) }
    public func setThreads(_ n: Int) { nb_learn_pool_set_threads(pool, Int32(n)) }

    private func dictionary(_ length: Int) throws -> OpaquePointer {
        lock.lock(); defer { lock.unlock() }
        if let d = dictionaries[length] { return d }
        guard (5...8).contains(length), let d = nb_dict_build(Int32(length), 0, 2) else { throw NerdleError("在线学习支持 5–8 格。") }
        dictionaries[length] = d
        return d
    }
    private func text(_ syms: UnsafePointer<UInt8>, _ n: Int) -> String {
        String(bytes:(0..<n).map { UInt8(bitPattern:nb_char_from_sym(Int32(syms[$0]))) }, encoding:.utf8) ?? ""
    }
    private static func colors(_ code: nb_fb, length: Int) -> [Int] { var n = Int(code); return (0..<length).map { _ in defer { n /= 3 }; return n % 3 } }

    /// Add a learner with fresh (zero) weights. Building the dictionary may take a moment the first time.
    public func add(_ config: LearnerConfig, name: String) async throws -> Int {
        guard let c = config.validated() else { throw NerdleError("学习规则无效：至少选择一个特征。") }
        return try await Task.detached(priority:.userInitiated) { try self.addNow(c, name:name) }.value
    }
    public func addNow(_ c: LearnerConfig, name: String) throws -> Int {
        let d = try dictionary(c.length)
        var native = c.native
        let id = nb_learn_add(pool, d, &native, name)
        guard id > 0 else { throw NerdleError("无法添加学习器（学习规则无效或已达 64 个）。") }
        return Int(id)
    }
    /// Load saved weights; returns the new id and the stored configuration.
    public func load(_ url: URL, name: String) async throws -> (Int, LearnerConfig) {
        try await Task.detached(priority:.userInitiated) { try self.loadNow(url, name:name) }.value
    }
    public func loadNow(_ url: URL, name: String) throws -> (Int, LearnerConfig) {
        var peek = nb_learn_config()
        guard nb_learn_peek(url.path, &peek) == NB_OK else { throw NerdleError("学习器存档无法读取。") }
        let d = try dictionary(Int(peek.len))
        let id = nb_learn_load(pool, d, url.path, name)
        guard id > 0 else { throw NerdleError("学习器存档格式不符。") }
        return (Int(id), LearnerConfig(peek))
    }
    @discardableResult public func save(_ id: Int, to url: URL) -> Bool { nb_learn_save(pool, Int32(id), url.path) == NB_OK }
    public func remove(_ id: Int) { _ = nb_learn_remove(pool, Int32(id)) }
    public func run(_ id: Int, _ on: Bool) { _ = nb_learn_run(pool, Int32(id), on ? 1 : 0) }
    public func reset(_ id: Int) { _ = nb_learn_reset(pool, Int32(id)) }

    public func stats(_ id: Int) -> LearnerStats? {
        var s = nb_learn_stats()
        guard nb_learn_stats_get(pool, Int32(id), &s) == NB_OK else { return nil }
        var r = LearnerStats()
        r.episodes = Int(s.episodes); r.wins = Int(s.wins); r.perSecond = s.eps_per_sec; r.winRate = s.win_rate
        r.averageGuesses = s.avg_guesses; r.averageReturn = s.avg_return; r.epsilon = s.epsilon; r.window = Int(s.window)
        r.running = s.running != 0; r.updates = Int(s.updates)
        return r
    }
    public func curve(_ id: Int, points: Int = 200) -> [LearnPoint] {
        var raw = [nb_learn_point](repeating:nb_learn_point(), count:max(1, points))
        let n = raw.withUnsafeMutableBufferPointer { nb_learn_curve(pool, Int32(id), $0.baseAddress, Int32(points)) }
        return raw.prefix(Int(max(0, n))).map { LearnPoint(episode:Int($0.episode), winRate:Double($0.win_rate), averageGuesses:Double($0.avg_guesses), averageReturn:Double($0.avg_return)) }
    }
    public func latest(_ id: Int) -> TrainingEpisode? {
        var e = nb_learn_episode()
        guard nb_learn_latest(pool, Int32(id), &e) == NB_OK else { return nil }
        return convert(e)
    }
    /// Greedy play (no training) on a given answer, for evaluation.
    public func play(_ id: Int, answer: String, seed: UInt64 = 1) -> TrainingEpisode? {
        var cfg = nb_learn_config()
        guard nb_learn_config_get(pool, Int32(id), &cfg) == NB_OK, let d = try? dictionary(Int(cfg.len)),
              let syms = try? NerdleEngine.symbols(answer, length:Int(cfg.len)) else { return nil }
        let index = syms.withUnsafeBufferPointer { nb_dict_find(d, $0.baseAddress) }
        guard index >= 0 else { return nil }
        var e = nb_learn_episode()
        guard nb_learn_play(pool, Int32(id), UInt32(index), seed, &e) == NB_OK else { return nil }
        return convert(e)
    }
    /// Next guess from this learner's greedy policy given the rows so far; nil when no candidate is left.
    public func suggest(_ id: Int, rows: [FeedbackRow], seed: UInt64 = 1) -> String? {
        var cfg = nb_learn_config()
        guard nb_learn_config_get(pool, Int32(id), &cfg) == NB_OK, let d = try? dictionary(Int(cfg.len)) else { return nil }
        var scratch = nb_learn_episode()
        let n = min(rows.count, Int(NB_MAX_ROWS))
        withUnsafeMutableBytes(of:&scratch.guess) { raw in
            for r in 0..<n {
                let s = (try? NerdleEngine.symbols(rows[r].equation)) ?? []
                for (i, v) in s.prefix(10).enumerated() { raw[r * 10 + i] = v }
            }
        }
        withUnsafeMutableBytes(of:&scratch.fb) { raw in
            let fbs = raw.bindMemory(to:nb_fb.self)
            for r in 0..<n { fbs[r] = NerdleEngine.feedbackCode(rows[r].colors) }
        }
        let g = withUnsafePointer(to:&scratch.guess.0) { gp in
            withUnsafePointer(to:&scratch.fb.0) { fp in nb_learn_suggest(pool, Int32(id), gp, fp, Int32(n), seed) }
        }
        guard g != UInt32.max, let p = nb_dict_syms(d, g) else { return nil }
        return text(p, Int(cfg.len))
    }

    private func convert(_ e: nb_learn_episode) -> TrainingEpisode {
        var e = e
        let len = Int(e.len), rows = Int(e.rows)
        let answer = withUnsafeBytes(of:&e.answer) { text($0.bindMemory(to:UInt8.self).baseAddress!, len) }
        let guesses: [String] = withUnsafeBytes(of:&e.guess) { raw in
            let b = raw.bindMemory(to:UInt8.self).baseAddress!
            return (0..<rows).map { text(b + $0 * 10, len) }
        }
        func arr<T>(_ tuple: inout some Any, _: T.Type) -> [T] {
            withUnsafeBytes(of:&tuple) { Array($0.bindMemory(to:T.self).prefix(rows)) }
        }
        let fb = arr(&e.fb, nb_fb.self), before = arr(&e.cands_before, UInt32.self), after = arr(&e.cands_after, UInt32.self)
        let actions = arr(&e.actions, Int32.self), prob = arr(&e.prob, Float.self), reward = arr(&e.reward, Float.self)
        let explored = arr(&e.explored, Int32.self), expert = arr(&e.expert, Int32.self)
        return TrainingEpisode(
            episode:Int(e.episode), length:len, answer:answer,
            rows:(0..<rows).map { FeedbackRow(equation:guesses[$0], colors:Self.colors(fb[$0], length:len)) },
            steps:(0..<rows).map { TrainingStep(id:$0, before:Int(before[$0]), after:Int(after[$0]), actions:Int(actions[$0]), probability:Double(prob[$0]), reward:Double(reward[$0]), explored:explored[$0] != 0, expert:expert[$0] >= 0 ? LearnerConfig.expertTitle(Int(expert[$0])) : nil) },
            won:e.won != 0, totalReturn:Double(e.total_return))
    }
}
