import Foundation

public enum Strategy: Int, CaseIterable, Codable, Identifiable, Sendable {
    case random, frequency, entropy, candidateEntropy, expected, lookahead, minimax, value, policy
    public var id: Int { rawValue }
    public var title: String { ["随机候选", "位置频率", "最大熵", "最大熵 · 仅候选", "期望步数", "两步前瞻", "最大组最小", "价值网络", "策略网络"][rawValue] }
    public var code: String { ["E1", "E2", "E3", "E3′", "E4", "E5", "E8", "ML-2", "ML-3"][rawValue] }
    public var detail: String { ["从仍然可能的答案中随机选取。", "优先覆盖常见位置与新字符。", "让下一次反馈提供更多信息。", "每次都从剩余候选中选择。", "同时权衡信息量与直接猜中的机会。", "为优先动作再向前看一步。", "让最坏情况下的候选组尽可能小。", "用自对弈训练的网络估计后续步数。", "在数学策略提供的动作中学习选择。"][rawValue] }
}
public enum PuzzleDifficulty: Int, CaseIterable, Identifiable, Codable, Sendable {
    case any, easy, normal, hard
    public var id: Int { rawValue }
    public var title: String { ["不限", "简单", "普通", "困难"][rawValue] }
}
public enum GameStatus: String, Codable, Sendable { case playing, won, lost }
public struct FeedbackRow: Codable, Identifiable, Sendable, Equatable {
    public var id: UUID = UUID()
    public var equation: String
    public var colors: [Int]
    public init(equation: String, colors: [Int]) { self.equation = equation; self.colors = colors }
}
public struct Puzzle: Codable, Identifiable, Sendable {
    public var id: UUID = UUID()
    public var answer: String
    public var length: Int
    public var title: String
    public var shareCode: String
    public var difficulty: PuzzleDifficulty
    public var commutative: Bool
}
public struct GameSession: Codable, Sendable {
    public var puzzle: Puzzle
    public var rows: [FeedbackRow] = []
    public var status: GameStatus = .playing
    public var usedHint = false
    public var equivalentWin = false
    public init(puzzle: Puzzle) { self.puzzle = puzzle }
    public var keyColors: [Character:Int] {
        var result: [Character:Int] = [:]
        for row in rows { for (c, color) in zip(row.equation,row.colors) { result[c] = max(result[c] ?? -1,color) } }
        return result
    }
}
public struct Suggestion: Codable, Identifiable, Sendable {
    public var id: String { equation }
    public var equation: String
    public var entropy: Double
    public var pWin: Double
    public var expected: Double
    public var candidate: Bool
}
public struct SessionSnapshot: Sendable {
    public var token: UUID
    public var length: Int
    public var rows: [FeedbackRow]
    public var candidates: Int
    public var recommended: String?
    public var suggestions: [Suggestion]
    public var sample: [String]
    public var solved: Bool
    public var commutative: Bool
}
public struct Bucket: Codable, Identifiable, Sendable {
    public var id: Int
    public var size: Int
    public var actual: Bool
}
public struct DemoMove: Codable, Identifiable, Sendable {
    public var id: Int
    public var row: FeedbackRow
    public var before: Int
    public var after: Int
    public var information: Double
    public var actualInformation: Double
    public var pWin: Double
    public var expected: Double
    public var milliseconds: Double
    public var buckets: [Bucket]
    public var suggestions: [Suggestion]
    /// false：这一步已显示，建议还在后台计算。
    public var suggestionsReady: Bool = true
}
public struct DemoSnapshot: Codable, Sendable {
    public var token: UUID
    public var puzzle: Puzzle
    public var strategy: Strategy
    public var moves: [DemoMove]
    public var done: Bool
    public var won: Bool
}
public struct BenchmarkResult: Codable, Identifiable, Sendable {
    public var id: Int { strategy.rawValue }
    public var strategy: Strategy
    public var games: Int
    public var average: Double
    public var worst: Int
    public var failures: Int
    public var histogram: [Int]
    public var milliseconds: Double
}
public struct BenchmarkProgress: Sendable {
    public var strategy: Strategy
    public var finished: Int
    public var total: Int
    public var results: [BenchmarkResult]
}
public struct AssetStatus: Sendable {
    public var length: Int
    public var equations: Int
    public var classes: Int
    public var book: Bool
    public var value: Bool
    public var policy: Bool
    public var curve: Bool
}
public struct NerdleError: LocalizedError, Sendable {
    public let message: String
    public init(_ message: String) { self.message = message }
    public var errorDescription: String? { message }
}
