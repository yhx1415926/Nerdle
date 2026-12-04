package cn.ustc.nerdle.mc;

import java.io.IOException;
import java.io.InputStream;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.time.LocalDate;
import java.util.List;
import java.util.Locale;

import static java.lang.foreign.ValueLayout.ADDRESS;
import static java.lang.foreign.ValueLayout.JAVA_DOUBLE;
import static java.lang.foreign.ValueLayout.JAVA_INT;
import static java.lang.foreign.ValueLayout.JAVA_LONG;

/**
 * 通过 Java FFM 调用 libnerdle_mc（C 核心 libnerdle + mc_bridge）。
 * 不依赖任何 Minecraft 类，方便单元测试。所有方法线程安全（C 端有全局锁）。
 */
public final class NativeNerdle {
	public static final int NB_OK = 0;
	public static final int STRAT_EXPECTED = 4; // E4 期望步数
	private static final String LIB_RESOURCE = "/natives/macos-aarch64/libnerdle_mc.dylib";
	// 开局库与模型；curveN.learned.txt 未优于默认曲线，按 core/data/README.md 不启用，不打包
	private static final String[] DATA_FILES = {"book8.bin", "book10.bin", "value8.bin", "value10.bin", "policy8.bin"};

	private static Path installDir;
	private static NativeNerdle instance;
	private static NerdleException loadError;

	/** 指定解压目录（通常为 <游戏目录>/nerdle）。在第一次 {@link #get()} 之前调用。 */
	public static synchronized void install(Path dir) {
		installDir = dir;
	}

	/** 加载本地库；失败时每次都抛出同一个带中文说明的异常。 */
	public static synchronized NativeNerdle get() throws NerdleException {
		if (instance != null) return instance;
		if (loadError != null) throw loadError;
		try {
			instance = load();
			return instance;
		} catch (NerdleException e) {
			loadError = e;
			throw e;
		} catch (Throwable t) {
			loadError = new NerdleException(-1, "无法加载 Nerdle 本地库：" + t);
			throw loadError;
		}
	}

	private static NativeNerdle load() throws IOException, NerdleException {
		String lib = System.getProperty("nerdle.native");
		String data = System.getProperty("nerdle.data");
		if (lib != null && data != null) return new NativeNerdle(Path.of(lib), Path.of(data));

		String os = System.getProperty("os.name", "").toLowerCase(Locale.ROOT);
		String arch = System.getProperty("os.arch", "").toLowerCase(Locale.ROOT);
		if (!os.contains("mac") || !(arch.equals("aarch64") || arch.equals("arm64"))) {
			throw new NerdleException(-1, "Nerdle 模组的 C 核心目前只编译了 Apple 芯片 macOS 版本（当前：" + os + " / " + arch + "）。");
		}
		Path dir = installDir != null ? installDir : Path.of(System.getProperty("java.io.tmpdir"), "nerdle-mc");
		Path dataDir = dir.resolve("data");
		Files.createDirectories(dataDir);
		Path libPath = dir.resolve("libnerdle_mc.dylib");
		extract(LIB_RESOURCE, libPath, true);
		for (String f : DATA_FILES) extract("/nerdle-data/" + f, dataDir.resolve(f), false);
		return new NativeNerdle(libPath, dataDir);
	}

	private static void extract(String resource, Path target, boolean required) throws IOException, NerdleException {
		try (InputStream in = NativeNerdle.class.getResourceAsStream(resource)) {
			if (in == null) {
				if (required) throw new NerdleException(-1, "模组 jar 中缺少 " + resource);
				return;
			}
			Path tmp = Files.createTempFile(target.getParent(), target.getFileName().toString(), ".tmp");
			Files.copy(in, tmp, StandardCopyOption.REPLACE_EXISTING);
			Files.move(tmp, target, StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
		}
	}

	// ---------------------------------------------------------------- 绑定

	private final MethodHandle strerror, strategyTitle, setDataDir, prepare, ready, dictSize, normalize,
		pick, custom, shareDecode, guess, hint, version;

	private NativeNerdle(Path lib, Path dataDir) {
		Linker linker = Linker.nativeLinker();
		SymbolLookup lookup = SymbolLookup.libraryLookup(lib, Arena.global());
		version = bind(linker, lookup, "mcb_version", FunctionDescriptor.of(ADDRESS));
		strerror = bind(linker, lookup, "mcb_strerror", FunctionDescriptor.of(ADDRESS, JAVA_INT));
		strategyTitle = bind(linker, lookup, "mcb_strategy_title", FunctionDescriptor.of(ADDRESS, JAVA_INT));
		setDataDir = bind(linker, lookup, "mcb_set_data_dir", FunctionDescriptor.ofVoid(ADDRESS));
		prepare = bind(linker, lookup, "mcb_prepare", FunctionDescriptor.of(JAVA_INT, JAVA_INT));
		ready = bind(linker, lookup, "mcb_ready", FunctionDescriptor.of(JAVA_INT, JAVA_INT));
		dictSize = bind(linker, lookup, "mcb_dict_size", FunctionDescriptor.of(JAVA_INT, JAVA_INT));
		normalize = bind(linker, lookup, "mcb_normalize", FunctionDescriptor.of(JAVA_INT, ADDRESS, JAVA_INT, ADDRESS));
		pick = bind(linker, lookup, "mcb_pick", FunctionDescriptor.of(JAVA_INT,
			JAVA_INT, JAVA_INT, JAVA_INT, JAVA_INT, JAVA_INT, JAVA_INT, JAVA_LONG, ADDRESS, ADDRESS));
		custom = bind(linker, lookup, "mcb_custom", FunctionDescriptor.of(JAVA_INT, ADDRESS, ADDRESS, ADDRESS));
		shareDecode = bind(linker, lookup, "mcb_share_decode", FunctionDescriptor.of(JAVA_INT, ADDRESS, ADDRESS, ADDRESS));
		guess = bind(linker, lookup, "mcb_guess", FunctionDescriptor.of(JAVA_INT,
			ADDRESS, JAVA_INT, ADDRESS, ADDRESS, ADDRESS, ADDRESS, ADDRESS, ADDRESS));
		hint = bind(linker, lookup, "mcb_hint", FunctionDescriptor.of(JAVA_INT,
			JAVA_INT, JAVA_INT, JAVA_INT, ADDRESS, ADDRESS, ADDRESS, ADDRESS, ADDRESS));
		try (Arena a = Arena.ofConfined()) {
			setDataDir.invokeExact(a.allocateFrom(dataDir.toAbsolutePath().toString()));
		} catch (Throwable t) {
			throw new IllegalStateException(t);
		}
	}

	private static MethodHandle bind(Linker linker, SymbolLookup lookup, String name, FunctionDescriptor fd) {
		MemorySegment sym = lookup.find(name).orElseThrow(() -> new IllegalStateException("本地库缺少符号 " + name));
		return linker.downcallHandle(sym, fd);
	}

	private static String cstr(MemorySegment p) {
		return p.equals(MemorySegment.NULL) ? "" : p.reinterpret(Long.MAX_VALUE).getString(0);
	}

	private NerdleException error(int code) {
		return new NerdleException(code, errorText(code));
	}

	public String errorText(int code) {
		try {
			return cstr((MemorySegment) strerror.invokeExact(code));
		} catch (Throwable t) {
			return "错误 " + code;
		}
	}

	private static RuntimeException rethrow(Throwable t) {
		if (t instanceof RuntimeException r) return r;
		if (t instanceof Error e) throw e;
		return new IllegalStateException(t);
	}

	// ---------------------------------------------------------------- 公开接口

	public String version() {
		try {
			return cstr((MemorySegment) version.invokeExact());
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	public String strategyTitle(int strategy) {
		try {
			return cstr((MemorySegment) strategyTitle.invokeExact(strategy));
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	/** 构建 len 格题库（10 格约 0.3 秒），已构建时立即返回。 */
	public void prepare(int len) throws NerdleException {
		int e;
		try {
			e = (int) prepare.invokeExact(len);
		} catch (Throwable t) {
			throw rethrow(t);
		}
		if (e != NB_OK) throw error(e);
	}

	public boolean ready(int len) {
		try {
			return (int) ready.invokeExact(len) != 0;
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	public long dictSize(int len) {
		try {
			return Integer.toUnsignedLong((int) dictSize.invokeExact(len));
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	/** 解析并按规则校验，返回规范 ASCII 形式（× → *，÷ → /）。len=0 接受 5–10 任意长度。 */
	public String normalize(String text, int len) throws NerdleException {
		try (Arena a = Arena.ofConfined()) {
			MemorySegment out = a.allocate(16);
			int e = (int) normalize.invokeExact(a.allocateFrom(text), len, out);
			if (e != NB_OK) throw error(e);
			return out.getString(0);
		} catch (NerdleException e) {
			throw e;
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	public Puzzle random(int len, int difficulty, long seed) throws NerdleException {
		String title = switch (difficulty) {
			case 1 -> "简单挑战";
			case 2 -> "普通挑战";
			case 3 -> "困难挑战";
			default -> "随机一题";
		};
		return pick(len, 0, difficulty, 0, 0, 0, seed, title);
	}

	public Puzzle daily(int len, LocalDate date) throws NerdleException {
		return pick(len, 1, 0, date.getYear(), date.getMonthValue(), date.getDayOfMonth(), 0,
			"每日一题 · " + date.getMonthValue() + "/" + date.getDayOfMonth());
	}

	private Puzzle pick(int len, int kind, int difficulty, int y, int m, int d, long seed, String title) throws NerdleException {
		try (Arena a = Arena.ofConfined()) {
			MemorySegment out = a.allocate(16), share = a.allocate(16);
			int e = (int) pick.invokeExact(len, kind, difficulty, y, m, d, seed, out, share);
			if (e != NB_OK) throw error(e);
			return new Puzzle(out.getString(0), share.getString(0), title);
		} catch (NerdleException e) {
			throw e;
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	/** 分享码（NB-…）或等式。等式须在本地题库中。 */
	public Puzzle open(String codeOrEquation) throws NerdleException {
		String s = codeOrEquation.trim();
		boolean code = s.regionMatches(true, 0, "NB-", 0, 3);
		try (Arena a = Arena.ofConfined()) {
			MemorySegment out = a.allocate(16), share = a.allocate(16);
			int e = code
				? (int) shareDecode.invokeExact(a.allocateFrom(s), out, share)
				: (int) custom.invokeExact(a.allocateFrom(s), out, share);
			if (e != NB_OK) {
				if (code) throw new NerdleException(e, "题码无效或校验未通过。");
				throw error(e);
			}
			return new Puzzle(out.getString(0), share.getString(0), code ? "分享题" : "自定义题");
		} catch (NerdleException e) {
			throw e;
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	/** 在 history 之后提交 guess。非法等式抛出异常且不消耗次数。 */
	public GuessResult guess(String answer, boolean commutative, List<String> history, String guessText) throws NerdleException {
		int len = answer.length();
		try (Arena a = Arena.ofConfined()) {
			MemorySegment colors = a.allocate(16), state = a.allocate(JAVA_INT), equiv = a.allocate(JAVA_INT),
				keys = a.allocate(16);
			int e = (int) guess.invokeExact(a.allocateFrom(answer), commutative ? 1 : 0,
				a.allocateFrom(String.join(",", history)), a.allocateFrom(guessText), colors, state, equiv, keys);
			if (e != NB_OK) throw error(e);
			byte[] c = colors.asSlice(0, len).toArray(ValueLayout.JAVA_BYTE);
			byte[] k = keys.asSlice(0, 15).toArray(ValueLayout.JAVA_BYTE);
			return new GuessResult(c, state.get(JAVA_INT, 0), equiv.get(JAVA_INT, 0) != 0, k);
		} catch (NerdleException e) {
			throw e;
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	/** 按策略给出下一猜（默认 E4 期望步数，开局走开局库）。 */
	public Hint hint(int len, int strategy, boolean commutative, List<String> history, List<byte[]> colors) throws NerdleException {
		try (Arena a = Arena.ofConfined()) {
			MemorySegment col = a.allocate(Math.max(1, (long) len * colors.size()));
			for (int r = 0; r < colors.size(); r++) {
				MemorySegment.copy(colors.get(r), 0, col, ValueLayout.JAVA_BYTE, (long) r * len, len);
			}
			MemorySegment out = a.allocate(16), cands = a.allocate(JAVA_INT), ent = a.allocate(JAVA_DOUBLE);
			int e = (int) hint.invokeExact(len, strategy, commutative ? 1 : 0,
				a.allocateFrom(String.join(",", history)), col, out, cands, ent);
			if (e != NB_OK) {
				if (e == 12 /* NB_E_NOT_IN_DICT */) throw new NerdleException(e, "没有与这些反馈一致的等式。");
				throw error(e);
			}
			return new Hint(out.getString(0), Integer.toUnsignedLong(cands.get(JAVA_INT, 0)), ent.get(JAVA_DOUBLE, 0));
		} catch (NerdleException e) {
			throw e;
		} catch (Throwable t) {
			throw rethrow(t);
		}
	}

	// ---------------------------------------------------------------- 结果类型

	public record Puzzle(String answer, String share, String title) {
		public int length() {
			return answer.length();
		}
	}

	/** colors：每格 0 黑 1 紫 2 绿；state：0 进行中 1 胜 2 负；keys：15 个符号的键盘颜色（0 未用 1 黑 2 紫 3 绿）。 */
	public record GuessResult(byte[] colors, int state, boolean equivalentWin, byte[] keys) {}

	public record Hint(String guess, long candidates, double entropy) {}
}
