import XCTest
@testable import NerdleKit

final class CriticalFlowTests: XCTestCase {
    func testSymbolsAndShare() async throws {
        XCTAssertEqual(try NerdleEngine.ascii(NerdleEngine.symbols("2×2=4")),"2*2=4")
        XCTAssertThrowsError(try NerdleEngine.symbols("1+2=4"))
        let engine = NerdleEngine()
        let puzzle = try await engine.custom("1+2=3")
        let imported = try await engine.imported(puzzle.shareCode)
        XCTAssertEqual(puzzle.answer,imported.answer)
        let first = try await engine.daily(length:5)
        let second = try await engine.daily(length:5)
        XCTAssertEqual(first.answer,second.answer)
    }
    func testGameDoesNotConsumeInvalidGuessAndAcceptsEquivalentWin() async throws {
        let engine = NerdleEngine()
        let game = GameSession(puzzle:try await engine.custom("1+2=3"))
        do { _ = try await engine.submit(game,equation:"1+2=4");XCTFail("invalid equation accepted") } catch {}
        XCTAssertTrue(game.rows.isEmpty)
        let won = try await engine.submit(game,equation:"2+1=3")
        XCTAssertEqual(won.status,.won);XCTAssertTrue(won.equivalentWin);XCTAssertEqual(won.rows.count,1)
        // Equivalent victory keeps the actual positional feedback from the shared core.
        XCTAssertEqual(won.rows[0].colors,[1,2,1,2,2])
        let restored = try JSONDecoder().decode(GameSession.self,from:JSONEncoder().encode(won))
        XCTAssertEqual(restored.puzzle.shareCode,won.puzzle.shareCode)
    }
    func testAssistantRollbackUndoAndCompletion() async throws {
        let engine = NerdleEngine()
        let start = try await engine.assistant(length:5,strategy:.expected,commutative:true)
        do { _ = try await engine.feedback(token:start.token,equation:"1+2=3",colors:[0,0,0,0,0]);XCTFail("contradiction accepted") } catch {}
        let won = try await engine.feedback(token:start.token,equation:"1+2=3",colors:[2,2,2,2,2])
        XCTAssertTrue(won.solved);XCTAssertEqual(won.rows.count,1)
        let (undone, draft) = try await engine.undo(token:start.token)
        XCTAssertEqual(undone.candidates,start.candidates);XCTAssertFalse(undone.solved);XCTAssertEqual(draft?.equation,"1+2=3")
        XCTAssertEqual(draft?.colors,[2,2,2,2,2]);await engine.close(start.token)
    }
    func testOneSmallReplayHasConsistentInformation() async throws {
        let engine = NerdleEngine()
        var demo = try await engine.demo(puzzle:engine.custom("1+2=3"),strategy:.expected)
        for _ in 0..<6 { if demo.done { break };demo = try await engine.step(token:demo.token) }
        XCTAssertTrue(demo.won)
        XCTAssertEqual(demo.moves.last?.after,1)
        XCTAssertTrue(demo.moves.allSatisfy { $0.after > 0 && $0.after <= $0.before && $0.actualInformation.isFinite })
        let data = try JSONEncoder().encode(demo)
        let replay = try JSONDecoder().decode(DemoSnapshot.self,from:data)
        XCTAssertEqual(replay.moves.count,demo.moves.count);await engine.close(demo.token)
    }
    func testBenchmarkHonorsCancellationBeforeGames() async throws {
        let engine = NerdleEngine()
        let task = Task { try await engine.benchmark(length:5,count:2,strategies:[.expected],commutative:true,progress:{ _ in }) }
        task.cancel()
        do { _ = try await task.value;XCTFail("cancel ignored") } catch is CancellationError {} catch { XCTFail("wrong error: \(error)") }
    }
    func testOfficialLinkEncodingWithoutNetwork() throws {
        let request = try ProLink.request(equation:"1+2=3")
        XCTAssertTrue(request.url!.absoluteString.contains("1%2B2%3D3%7C2"))
        XCTAssertEqual(request.url!.host,"api.nerdlegame.com")
        let url = try ProLink.url(response:Data("test-code_42".utf8))
        XCTAssertEqual(url.host,"pro.nerdlegame.com")
        XCTAssertTrue(url.path.hasSuffix("/6/EOCFd²³"))
        XCTAssertThrowsError(try ProLink.url(response:Data("<html>error</html>".utf8)))
    }
}
