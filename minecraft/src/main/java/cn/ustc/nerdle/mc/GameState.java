package cn.ustc.nerdle.mc;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * 一局 Nerdle 的状态（GUI 与世界棋盘共用）。颜色和胜负总是由 C 核心重新计算，这里只记录结果。
 */
public final class GameState {
	public static final int MAX_ROWS = 6;
	public static final String SYMBOLS = "0123456789+-*/=";

	public enum Status { PLAYING, WON, LOST }

	private final NativeNerdle.Puzzle puzzle;
	private final boolean commutative;
	private final List<String> rows = new ArrayList<>();
	private final List<byte[]> colors = new ArrayList<>();
	private byte[] keys = new byte[15];
	private Status status = Status.PLAYING;
	private boolean equivalentWin;

	public GameState(NativeNerdle.Puzzle puzzle, boolean commutative) {
		this.puzzle = puzzle;
		this.commutative = commutative;
	}

	/** 从存档恢复：逐行重放，颜色与胜负由 C 核心重算；任何一行不合法都会抛出异常。 */
	public static GameState replay(NativeNerdle n, NativeNerdle.Puzzle puzzle, boolean commutative, List<String> history)
		throws NerdleException {
		GameState g = new GameState(puzzle, commutative);
		for (String row : history) g.submit(n, row);
		return g;
	}

	public NativeNerdle.Puzzle puzzle() {
		return puzzle;
	}

	public int length() {
		return puzzle.length();
	}

	public boolean commutative() {
		return commutative;
	}

	public List<String> rows() {
		return Collections.unmodifiableList(rows);
	}

	public List<byte[]> colors() {
		return Collections.unmodifiableList(colors);
	}

	/** 键盘颜色：0 未用 1 黑 2 紫 3 绿。 */
	public int keyColor(char c) {
		int i = SYMBOLS.indexOf(c);
		return i < 0 ? 0 : keys[i];
	}

	public Status status() {
		return status;
	}

	public boolean equivalentWin() {
		return equivalentWin;
	}

	public boolean over() {
		return status != Status.PLAYING;
	}

	/** 提交一次猜测（会先规范化 × ÷ −）。非法时抛出异常，不消耗次数。 */
	public NativeNerdle.GuessResult submit(NativeNerdle n, String text) throws NerdleException {
		if (over()) throw new NerdleException(13, "本局已结束。");
		String guess = n.normalize(text, length());
		NativeNerdle.GuessResult r = n.guess(puzzle.answer(), commutative, rows, guess);
		rows.add(guess);
		colors.add(r.colors());
		keys = Arrays.copyOf(r.keys(), 15);
		status = r.state() == 1 ? Status.WON : r.state() == 2 ? Status.LOST : Status.PLAYING;
		equivalentWin = r.equivalentWin();
		return r;
	}

	public NativeNerdle.Hint hint(NativeNerdle n) throws NerdleException {
		if (over()) throw new NerdleException(13, "本局已结束。");
		return n.hint(length(), NativeNerdle.STRAT_EXPECTED, commutative, rows, colors);
	}

	/** 显示用：* / - 换成 × ÷ −。 */
	public static String display(char c) {
		return switch (c) {
			case '*' -> "×";
			case '/' -> "÷";
			case '-' -> "−";
			default -> String.valueOf(c);
		};
	}

	public static String display(String s) {
		StringBuilder b = new StringBuilder();
		for (int i = 0; i < s.length(); i++) b.append(display(s.charAt(i)));
		return b.toString();
	}

	public String resultText() {
		return switch (status) {
			case WON -> (equivalentWin ? "交换律等价判胜！" : "猜中了！") + "用了 " + rows.size() + " 次，答案 " + display(puzzle.answer());
			case LOST -> "次数用完，答案是 " + display(puzzle.answer());
			case PLAYING -> "第 " + (rows.size() + 1) + "/" + MAX_ROWS + " 次";
		};
	}
}
