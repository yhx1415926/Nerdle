import XCTest
@testable import NerdleApp
import NerdleKit

@MainActor final class AppModelTests: XCTestCase {
    private func defaults() -> UserDefaults {
        let name = "NerdleAppTests.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName:name)!
        defaults.removePersistentDomain(forName:name)
        addTeardownBlock { defaults.removePersistentDomain(forName:name) }
        return defaults
    }

    func testCursorEditingAndAtomicPaste() async throws {
        let model = AppModel(defaults:defaults())
        model.play(try await model.engine.custom("1+2=3"))
        model.key("1+2=3")
        XCTAssertEqual(model.inputCursor,5)
        model.key("home");model.key("right");model.key("forwardDelete")
        XCTAssertEqual(model.input,"12=3")
        model.key("＋")
        XCTAssertEqual(model.input,"1+2=3")
        XCTAssertEqual(model.inputCursor,2)
        model.key("delete")
        XCTAssertEqual(model.input,"12=3")
        XCTAssertEqual(model.inputCursor,1)
        model.pasteInput(" ２ × ２ ＝ ４ \n")
        XCTAssertEqual(model.input,"2*2=4")
        XCTAssertEqual(model.inputCursor,5)
        model.pasteInput("11+22=33")
        XCTAssertEqual(model.input,"2*2=4","Overlong paste must preserve the current draft")
        XCTAssertTrue(model.noteIsError)
        model.pasteInput("1+a=3")
        XCTAssertEqual(model.input,"2*2=4","Invalid paste must preserve the current draft")
        model.key("clear")
        XCTAssertEqual(model.input,"");XCTAssertEqual(model.inputCursor,0)
    }

    func testRestoresSettingsAndRepairsStatisticsAndSession() async throws {
        let defaults = self.defaults()
        defaults.set(8,forKey:"length")
        defaults.set(PuzzleDifficulty.hard.rawValue,forKey:"difficulty")
        var statistics = PlayStatistics()
        let id = UUID()
        statistics.completed = [id,id];statistics.won = 80;statistics.best = 90
        statistics.streak = -2;statistics.hints = 90;statistics.distribution = [99,-1,100]
        defaults.set(try JSONEncoder().encode(statistics),forKey:"stats")
        let engine = NerdleEngine()
        var game = GameSession(puzzle:try await engine.custom("1+2=3"))
        game.status = .won
        defaults.set(try JSONEncoder().encode(game),forKey:"game")
        defaults.set("２ + １ = ３",forKey:"draft")
        let model = AppModel(defaults:defaults)
        XCTAssertEqual(model.length,8);XCTAssertEqual(model.difficulty,.hard)
        XCTAssertEqual(model.stats.completed.count,1);XCTAssertEqual(model.stats.won,1)
        XCTAssertEqual(model.stats.streak,0);XCTAssertEqual(model.stats.best,1)
        XCTAssertEqual(model.stats.hints,1)
        XCTAssertEqual(model.stats.distribution,[0,0,1,0,0,0,0])
        XCTAssertEqual(model.game?.status,.playing,"Stored status must be derived from actual guesses")
        XCTAssertEqual(model.input,"2+1=3");XCTAssertEqual(model.inputCursor,5)
        XCTAssertTrue(model.history.isEmpty)
        model.length = 10;model.difficulty = .easy
        let restored = AppModel(defaults:defaults)
        XCTAssertEqual(restored.length,10);XCTAssertEqual(restored.difficulty,.easy)
    }

    func testInvalidSaveDoesNotReachTheBoardAndWarmPreservesWarning() async throws {
        let defaults = self.defaults(),engine = NerdleEngine()
        var game = GameSession(puzzle:try await engine.custom("1+2=3"))
        game.puzzle.length = 10
        defaults.set(try JSONEncoder().encode(game),forKey:"game")
        let model = AppModel(defaults:defaults)
        XCTAssertNil(model.game);XCTAssertTrue(model.noteIsError)
        let warning = model.note
        model.warm(lengths:[5])
        model.warm(lengths:[5])
        XCTAssertEqual(model.note,warning,"Automatic startup preparation must preserve the recovery warning")
        await model.operation?.value
        XCTAssertEqual(model.note,warning);XCTAssertTrue(model.noteIsError)
        XCTAssertFalse(model.busy);XCTAssertNotNil(model.assets[5])
        XCTAssertNil(model.assets[8]);XCTAssertNil(model.assets[10])
    }

    func testCompletedHistoryIsBoundedPersistentAndDeduplicated() async throws {
        let defaults = self.defaults(),model = AppModel(defaults:defaults)
        let initial = GameSession(puzzle:try await model.engine.custom("1+2=3"))
        var won = try await model.engine.submit(initial,equation:"1+2=3")
        for _ in 0..<52 { won.puzzle.id = UUID();model.record(won) }
        model.record(won)
        XCTAssertEqual(model.history.count,50);XCTAssertEqual(model.stats.completed.count,52)
        XCTAssertEqual(model.history.first?.puzzle.id,won.puzzle.id)
        let restored = AppModel(defaults:defaults)
        XCTAssertEqual(restored.history.count,50);XCTAssertEqual(restored.stats.won,52)
        XCTAssertEqual(restored.history.first?.puzzle.id,won.puzzle.id)
    }

    func testPlaybackOwnsBusyStateUntilCancellationCompletes() async throws {
        let model = AppModel(defaults:defaults())
        let puzzle = try await model.engine.custom("1+2=3")
        model.demo = try await model.engine.demo(puzzle:puzzle,strategy:.expected)
        model.togglePlayback()
        XCTAssertTrue(model.autoplay);XCTAssertTrue(model.busy)
        model.openEditor(.share)
        XCTAssertNil(model.editor,"A busy menu command must not open an unusable editor")
        let task = model.playback
        model.stopPlayback()
        XCTAssertFalse(model.autoplay);XCTAssertTrue(model.busy)
        await task?.value
        XCTAssertFalse(model.busy);XCTAssertNil(model.playback)
        model.openEditor(.share)
        XCTAssertEqual(model.editor,.share)
        await model.engine.close(model.demo!.token)
    }

    func testPauseAfterCompletedStepKeepsReplayInSync() async throws {
        let model = AppModel(defaults:defaults())
        let opening = try await model.engine.assistant(length:5,strategy:.expected,commutative:false)
        // Choose a target different from the deterministic opener so playback is still active after step one.
        let target = opening.recommended == "1+2=3" ? "9-8=1" : "1+2=3"
        await model.engine.close(opening.token)
        let puzzle = try await model.engine.custom(target,commutative:false)
        model.demo = try await model.engine.demo(puzzle:puzzle,strategy:.expected)
        model.togglePlayback()
        let deadline = Date().addingTimeInterval(3)
        while model.demo?.moves.isEmpty == true,Date() < deadline {
            try await Task.sleep(nanoseconds:10_000_000)
        }
        let task = model.playback
        model.stopPlayback()
        await task?.value
        let paused = try XCTUnwrap(model.demo)
        XCTAssertFalse(paused.moves.isEmpty,"Playback must execute a real solver step before pausing")
        XCTAssertFalse(paused.done,"The fixture should pause before solving")
        XCTAssertEqual(model.demoSelected,paused.moves.count-1)
        XCTAssertFalse(model.busy);XCTAssertFalse(model.autoplay)

        model.stepDemo()
        await model.operation?.value
        let resumed = try XCTUnwrap(model.demo)
        XCTAssertEqual(resumed.moves.count,paused.moves.count+1,"The displayed replay and engine must resume from the same step")
        XCTAssertEqual(Array(resumed.moves.prefix(paused.moves.count)).map(\.row),paused.moves.map(\.row))
        XCTAssertEqual(model.demoSelected,resumed.moves.count-1)
        XCTAssertFalse(model.busy)
        await model.engine.close(resumed.token)
    }

    /// 机器解题页键盘：Return 开题与下一步，← → 查看各步，R 换新题；一局结束后 R 开新游戏。
    func testSolverAndGameKeyboardShortcuts() async throws {
        let model = AppModel(defaults:defaults())
        model.length = 6
        model.solverKey("enter");await model.operation?.value
        let first = try XCTUnwrap(model.demo)
        XCTAssertTrue(first.moves.isEmpty)
        model.solverKey("enter");await model.operation?.value
        model.solverKey("enter");await model.operation?.value
        let stepped = try XCTUnwrap(model.demo)
        XCTAssertEqual(stepped.token,first.token)
        XCTAssertGreaterThanOrEqual(stepped.moves.count,1)
        if stepped.moves.count >= 2 {
            XCTAssertEqual(model.demoSelected,stepped.moves.count-1)
            model.solverKey("left");XCTAssertEqual(model.demoSelected,stepped.moves.count-2)
            model.solverKey("right");XCTAssertEqual(model.demoSelected,stepped.moves.count-1)
        }
        model.solverKey("right");XCTAssertEqual(model.demoSelected,stepped.moves.count-1,"不能越过最后一步")
        model.solverKey("r");await model.operation?.value
        XCTAssertNotEqual(model.demo?.token,first.token)
        XCTAssertEqual(model.demo?.moves.count,0)
        // 演示走完后 Return 开新题
        while model.demo?.done == false { model.solverKey("enter");await model.operation?.value }
        let finished = model.demo?.token
        model.solverKey("enter");await model.operation?.value
        XCTAssertNotEqual(model.demo?.token,finished)
        // 游戏页：进行中 R 不会换题；结束后 R 开新题
        model.play(try await model.engine.custom("1+2=3"))
        model.key("r");XCTAssertEqual(model.game?.puzzle.answer,"1+2=3")
        model.key("1+2=3");model.key("enter");await model.operation?.value
        XCTAssertEqual(model.game?.status,.won)
        model.key("r");await model.operation?.value
        XCTAssertEqual(model.game?.status,.playing)
        XCTAssertEqual(model.game?.rows.count,0)
    }
}
