package cn.ustc.nerdle.mc;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

import java.time.LocalDate;
import java.util.List;

import org.junit.jupiter.api.Test;

/** 通过 FFM 调用本地库，结果须与终端版 / mc_bridge C 测试一致。 */
class NativeNerdleTest {
	private static NativeNerdle n() throws NerdleException {
		return NativeNerdle.get();
	}

	@Test
	void normalizeAndErrors() throws Exception {
		assertEquals("3*4=12", n().normalize("3×4=12", 0));
		NerdleException e = assertThrows(NerdleException.class, () -> n().normalize("12+35-7=41", 10));
		assertEquals(11, e.code());
		assertFalse(e.getMessage().isEmpty());
		assertEquals(1, assertThrows(NerdleException.class, () -> n().normalize("1+1=2", 10)).code());
	}

	@Test
	void dailyMatchesTerminal() throws Exception {
		LocalDate d = LocalDate.of(2026, 11, 17);
		assertEquals("NB-5CJW0M978E", n().daily(10, d).share());
		assertEquals("NB-3EK1Y48QZ8", n().daily(8, d).share());
		assertEquals("74*3=222", n().daily(8, d).answer());
	}

	@Test
	void commutativeWinAndLoss() throws Exception {
		NativeNerdle.Puzzle p = n().open("12+35-7=40");
		GameState g = new GameState(p, true);
		g.submit(n(), "35−7+12=40");
		assertEquals(GameState.Status.WON, g.status());
		assertTrue(g.equivalentWin());

		GameState h = new GameState(p, false);
		for (int i = 0; i < 6; i++) h.submit(n(), "56+4-31=29");
		assertEquals(GameState.Status.LOST, h.status());
		assertThrows(NerdleException.class, () -> h.submit(n(), "56+4-31=29"));
	}

	@Test
	void illegalGuessDoesNotConsumeRow() throws Exception {
		GameState g = new GameState(n().open("12+35-7=40"), true);
		assertThrows(NerdleException.class, () -> g.submit(n(), "12+35-7=41"));
		assertEquals(0, g.rows().size());
		g.submit(n(), "12+35-7=40");
		assertArrayEquals(new byte[] {2, 2, 2, 2, 2, 2, 2, 2, 2, 2}, g.colors().get(0));
		assertEquals(3, g.keyColor('='));
		assertEquals(0, g.keyColor('9'));
	}

	@Test
	void hintUsesOpeningBook() throws Exception {
		GameState g = new GameState(n().random(10, 0, 7), true);
		NativeNerdle.Hint h = g.hint(n());
		assertEquals("76+3-21=58", h.guess());
		assertEquals(1404041, h.candidates());
		g.submit(n(), h.guess());
		if (!g.over()) {
			NativeNerdle.Hint h2 = g.hint(n());
			assertTrue(h2.candidates() >= 1 && h2.candidates() < 1404041);
		}
	}

	@Test
	void shareRoundTrip() throws Exception {
		NativeNerdle.Puzzle p = n().random(8, 3, 99);
		NativeNerdle.Puzzle q = n().open(p.share());
		assertEquals(p.answer(), q.answer());
		assertThrows(NerdleException.class, () -> n().open("NB-0000000000"));
	}

	@Test
	void replayRecomputesColors() throws Exception {
		NativeNerdle.Puzzle p = n().open("12+35-7=40");
		GameState g = GameState.replay(n(), p, true, List.of("56+4-31=29", "12+35-7=40"));
		assertEquals(2, g.rows().size());
		assertEquals(GameState.Status.WON, g.status());
	}
}
