import XCTest
@testable import NerdleKit

final class LearningTests: XCTestCase {
    func testPresetRoundTripsThroughCodableAndValidation() throws {
        for a in LearnAlgorithm.allCases {
            let c = LearnerConfig.preset(a,length:5)
            XCTAssertEqual(c.algorithm,a);XCTAssertEqual(c.length,5)
            XCTAssertEqual(try JSONDecoder().decode(LearnerConfig.self,from:JSONEncoder().encode(c)),c)
            XCTAssertEqual(c.validated(),c,"Presets are already valid")
        }
        var bad = LearnerConfig.preset(.qlearn);bad.features = 0
        XCTAssertNil(bad.validated(),"A learner that sees no features cannot work")
        var clamped = LearnerConfig.preset(.cem);clamped.population = 999;clamped.actions = 1
        XCTAssertEqual(clamped.validated()?.population,64);XCTAssertEqual(clamped.validated()?.actions,2)
    }

    func testTrainsFromZeroAndExposesEpisodesCurvesAndSuggestions() async throws {
        let engine = LearningEngine(threads:2)
        let id = try await engine.add(.preset(.qlearn,length:5),name:"q")
        XCTAssertNil(engine.latest(id),"No game has been played before training starts")
        engine.run(id,true)
        let deadline = Date().addingTimeInterval(20)
        while (engine.stats(id)?.episodes ?? 0) < 300,Date() < deadline { try await Task.sleep(nanoseconds:20_000_000) }
        engine.run(id,false)
        try await Task.sleep(nanoseconds:500_000_000) // let an in-flight batch finish
        let s = try XCTUnwrap(engine.stats(id))
        XCTAssertGreaterThanOrEqual(s.episodes,300);XCTAssertFalse(s.running)
        let e = try XCTUnwrap(engine.latest(id))
        XCTAssertEqual(e.length,5);XCTAssertEqual(e.rows.count,e.steps.count)
        XCTAssertTrue(e.rows.allSatisfy { $0.equation.count == 5 && $0.colors.count == 5 })
        XCTAssertEqual(e.won,e.rows.last?.colors.allSatisfy { $0 == 2 } ?? false)
        XCTAssertFalse(engine.curve(id).isEmpty)
        let guess = try XCTUnwrap(engine.suggest(id,rows:[]))
        XCTAssertNoThrow(try NerdleEngine.symbols(guess,length:5))
        let replay = try XCTUnwrap(engine.play(id,answer:"1+2=3"))
        XCTAssertEqual(replay.answer,"1+2=3")

        let file = FileManager.default.temporaryDirectory.appendingPathComponent("\(UUID().uuidString).nblrn")
        defer { try? FileManager.default.removeItem(at:file) }
        XCTAssertTrue(engine.save(id,to:file))
        let (copy,config) = try await engine.load(file,name:"copy")
        XCTAssertEqual(config.algorithm,.qlearn)
        XCTAssertEqual(engine.stats(copy)?.episodes,s.episodes)
        XCTAssertEqual(engine.play(copy,answer:"1+2=3")?.rows.map(\.equation),replay.rows.map(\.equation),"Loaded weights play identically")
        engine.setThreads(1);XCTAssertEqual(engine.threads,1)
        engine.remove(copy);XCTAssertNil(engine.stats(copy))
    }

    @MainActor func testParsesTheOfficialBoardIncludingPendingInputAndUsedKeys() throws {
        // Shape captured from nerdlegame.com: aria-label "<char> <state>", empty cells "  undefined".
        let json = #"{"rows":[[["4","present"],["8","absent"],["-","absent"],["3","correct"],["2","present"],["=","correct"],["1","present"],["6","absent"]],[["1",""],["2",""],["",""],["",""],["",""],["",""],["",""],["",""]],[["",""],["",""],["",""],["",""],["",""],["",""],["",""],["",""]]]}"#
        let b = try WebBoard.parse(json)
        XCTAssertEqual(b.length,8);XCTAssertEqual(b.rowCount,3)
        XCTAssertEqual(b.rows.map(\.equation),["48-32=16"]);XCTAssertEqual(b.rows.first?.colors,[1,0,0,2,1,2,1,0])
        XCTAssertEqual(b.pending,"12");XCTAssertFalse(b.over)
        let won = try WebBoard.parse(#"{"rows":[[["1","correct"],["+","correct"],["2","correct"],["=","correct"],["3","correct"]]]}"#)
        XCTAssertTrue(won.won);XCTAssertTrue(won.over)
        XCTAssertThrowsError(try WebBoard.parse(#"{"rows":[]}"#))
        XCTAssertEqual(ChromeBridge.label("-"),"minus");XCTAssertNil(ChromeBridge.label("x"))
        XCTAssertTrue(ChromeBridge.pressScript("4").contains("split(/\\s+/)[0]"),"Used keys gain a state suffix, e.g. \"4 present\"")
    }

    func testAdviceForAnObservedBoard() async throws {
        let engine = NerdleEngine()
        let first = try await engine.advise(length:5,rows:[],strategy:.expected,commutative:false)
        XCTAssertNoThrow(try NerdleEngine.symbols(first.guess,length:5))
        let fb = FeedbackRow(equation:"1+2=3",colors:[0,0,0,2,0])
        let next = try await engine.advise(length:5,rows:[fb],strategy:.expected,commutative:false)
        XCTAssertLessThan(next.candidates,first.candidates)
        do { _ = try await engine.advise(length:5,rows:[FeedbackRow(equation:"1+2=3",colors:[2,2,2,2,1])],strategy:.expected,commutative:false);XCTFail() } catch {}
    }
}
