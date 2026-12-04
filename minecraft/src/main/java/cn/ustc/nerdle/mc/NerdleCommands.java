package cn.ustc.nerdle.mc;

import static net.minecraft.commands.Commands.argument;
import static net.minecraft.commands.Commands.literal;

import java.time.LocalDate;
import java.util.List;
import java.util.concurrent.ThreadLocalRandom;

import com.mojang.brigadier.CommandDispatcher;
import com.mojang.brigadier.arguments.IntegerArgumentType;
import com.mojang.brigadier.arguments.StringArgumentType;
import com.mojang.brigadier.context.CommandContext;
import com.mojang.brigadier.exceptions.CommandSyntaxException;

import net.minecraft.ChatFormatting;
import net.minecraft.commands.CommandSourceStack;
import net.minecraft.commands.Commands;
import net.minecraft.commands.SharedSuggestionProvider;
import net.minecraft.core.Direction;
import net.minecraft.network.chat.ClickEvent;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.HoverEvent;
import net.minecraft.network.chat.MutableComponent;
import net.minecraft.server.MinecraftServer;
import net.minecraft.server.level.ServerPlayer;

/**
 * /nerdle 命令：所有人共享世界里的一局（有棋盘时同时显示在方块墙上，没有棋盘时只在聊天栏显示）。
 */
public final class NerdleCommands {
	private static final List<String> MODES = List.of("random", "daily", "easy", "normal", "hard");

	private NerdleCommands() {}

	public static void register(CommandDispatcher<CommandSourceStack> d) {
		d.register(literal("nerdle")
			.executes(NerdleCommands::status)
			.then(literal("new")
				.executes(c -> newGame(c, "random", 10))
				.then(argument("mode", StringArgumentType.word())
					.suggests((c, b) -> SharedSuggestionProvider.suggest(MODES, b))
					.executes(c -> newGame(c, StringArgumentType.getString(c, "mode"), 10))
					.then(argument("length", IntegerArgumentType.integer(5, 10))
						.executes(c -> newGame(c, StringArgumentType.getString(c, "mode"),
							IntegerArgumentType.getInteger(c, "length"))))))
			.then(literal("open")
				.then(argument("code", StringArgumentType.greedyString())
					.executes(c -> open(c, StringArgumentType.getString(c, "code")))))
			.then(literal("guess")
				.then(argument("equation", StringArgumentType.greedyString())
					.executes(c -> guess(c, StringArgumentType.getString(c, "equation")))))
			.then(literal("hint").executes(NerdleCommands::hint))
			.then(literal("share").executes(NerdleCommands::share))
			.then(literal("status").executes(NerdleCommands::status))
			.then(literal("board")
				.then(literal("create").executes(NerdleCommands::createBoard))
				.then(literal("remove").executes(NerdleCommands::removeBoard))
				.then(literal("refresh").executes(NerdleCommands::refreshBoard))));
	}

	// ---------------------------------------------------------------- 出题

	private static int newGame(CommandContext<CommandSourceStack> c, String mode, int length) {
		CommandSourceStack src = c.getSource();
		if (!MODES.contains(mode)) {
			src.sendFailure(Component.literal("未知模式：" + mode + "（可用 random / daily / easy / normal / hard）"));
			return 0;
		}
		long seed = ThreadLocalRandom.current().nextLong() | 1;
		LocalDate today = LocalDate.now();
		int difficulty = switch (mode) {
			case "easy" -> 1;
			case "normal" -> 2;
			case "hard" -> 3;
			default -> 0;
		};
		src.sendSuccess(() -> Component.literal("正在出题…").withStyle(ChatFormatting.GRAY), false);
		start(src, n -> mode.equals("daily") ? n.daily(length, today) : n.random(length, difficulty, seed));
		return 1;
	}

	private static int open(CommandContext<CommandSourceStack> c, String code) {
		start(c.getSource(), n -> n.open(code));
		return 1;
	}

	private static void start(CommandSourceStack src, NerdleService.Job<NativeNerdle.Puzzle> job) {
		MinecraftServer server = src.getServer();
		NerdleService.submit(job).whenComplete((p, t) -> server.execute(() -> {
			if (t != null) {
				src.sendFailure(Component.literal(NerdleService.message(t)));
				return;
			}
			BoardData data = BoardData.get(server);
			data.startGame(new GameState(p, true));
			WorldBoard.render(server, data);
			WorldBoard.sound(server, data, "minecraft:block.note_block.chime", 1.0f);
			broadcast(server, Component.literal("Nerdle 新题：" + p.title() + "（" + p.length() + " 格，6 次机会）。用 ")
				.append(suggest("/nerdle guess ", "/nerdle guess <等式>"))
				.append(" 提交。").withStyle(ChatFormatting.GOLD));
		}));
	}

	// ---------------------------------------------------------------- 猜测与提示

	private static int guess(CommandContext<CommandSourceStack> c, String text) {
		CommandSourceStack src = c.getSource();
		MinecraftServer server = src.getServer();
		BoardData data = BoardData.get(server);
		GameState g = data.game();
		if (g == null) {
			src.sendFailure(Component.literal("还没有题目，先输入 /nerdle new"));
			return 0;
		}
		if (g.over()) {
			src.sendFailure(Component.literal("本局已结束：" + g.resultText() + "。输入 /nerdle new 开新题。"));
			return 0;
		}
		try {
			// 只算反馈，不需要题库，直接在服务端线程执行，保证多人同时提交时按顺序生效
			g.submit(NativeNerdle.get(), text);
		} catch (NerdleException e) {
			src.sendFailure(Component.literal(e.getMessage()));
			return 0;
		}
		data.syncRows();
		WorldBoard.render(server, data);
		String who = src.getTextName();
		int row = g.rows().size() - 1;
		broadcast(server, Component.literal(who + "：").withStyle(ChatFormatting.GRAY)
			.append(coloredRow(g.rows().get(row), g.colors().get(row))));
		switch (g.status()) {
			case WON -> {
				WorldBoard.sound(server, data, "minecraft:entity.player.levelup", 1.0f);
				broadcast(server, Component.literal("🎉 " + g.resultText()).withStyle(ChatFormatting.GREEN));
			}
			case LOST -> {
				WorldBoard.sound(server, data, "minecraft:block.note_block.bass", 0.6f);
				broadcast(server, Component.literal(g.resultText()).withStyle(ChatFormatting.RED));
			}
			case PLAYING -> WorldBoard.sound(server, data, "minecraft:block.note_block.pling", 0.8f + 0.1f * row);
		}
		return 1;
	}

	private static int hint(CommandContext<CommandSourceStack> c) {
		CommandSourceStack src = c.getSource();
		MinecraftServer server = src.getServer();
		GameState g = BoardData.get(server).game();
		if (g == null || g.over()) {
			src.sendFailure(Component.literal(g == null ? "还没有题目，先输入 /nerdle new" : "本局已结束。"));
			return 0;
		}
		List<String> rows = List.copyOf(g.rows());
		List<byte[]> colors = List.copyOf(g.colors());
		int len = g.length();
		boolean comm = g.commutative();
		src.sendSuccess(() -> Component.literal("正在计算提示…").withStyle(ChatFormatting.GRAY), false);
		NerdleService.submit(n -> n.hint(len, NativeNerdle.STRAT_EXPECTED, comm, rows, colors))
			.whenComplete((h, t) -> server.execute(() -> {
				if (t != null) {
					src.sendFailure(Component.literal(NerdleService.message(t)));
					return;
				}
				src.sendSuccess(() -> Component.literal("提示（E4 期望步数）：")
					.append(suggest("/nerdle guess " + h.guess(), GameState.display(h.guess())).withStyle(ChatFormatting.AQUA))
					.append(String.format("　剩余 %d 个候选，信息量 %.2f bit（点击填入）", h.candidates(), h.entropy()))
					.withStyle(ChatFormatting.YELLOW), false);
			}));
		return 1;
	}

	private static int share(CommandContext<CommandSourceStack> c) {
		GameState g = BoardData.get(c.getSource().getServer()).game();
		if (g == null) {
			c.getSource().sendFailure(Component.literal("还没有题目。"));
			return 0;
		}
		String code = g.puzzle().share();
		c.getSource().sendSuccess(() -> Component.literal("题码：").append(Component.literal(code)
			.withStyle(s -> s.withColor(ChatFormatting.AQUA).withUnderlined(true)
				.withClickEvent(new ClickEvent.CopyToClipboard(code))
				.withHoverEvent(new HoverEvent.ShowText(Component.literal("点击复制")))))
			.append("（终端版、macOS 版和 /nerdle open 都能打开）"), false);
		return 1;
	}

	private static int status(CommandContext<CommandSourceStack> c) {
		CommandSourceStack src = c.getSource();
		GameState g = BoardData.get(src.getServer()).game();
		if (g == null) {
			src.sendSuccess(() -> Component.literal("Nerdle：/nerdle new [random|daily|easy|normal|hard] [长度]、"
				+ "/nerdle guess <等式>、/nerdle hint、/nerdle share、/nerdle open <题码>；"
				+ "OP 可用 /nerdle board create 在面前搭一面棋盘墙。按 N 打开个人 GUI 版。"), false);
			return 1;
		}
		src.sendSuccess(() -> Component.literal(g.puzzle().title() + " · " + g.resultText()).withStyle(ChatFormatting.GOLD), false);
		for (int i = 0; i < g.rows().size(); i++) {
			MutableComponent row = coloredRow(g.rows().get(i), g.colors().get(i));
			src.sendSuccess(() -> row, false);
		}
		return 1;
	}

	// ---------------------------------------------------------------- 棋盘

	private static int createBoard(CommandContext<CommandSourceStack> c) throws CommandSyntaxException {
		CommandSourceStack src = c.getSource();
		if (!canBuild(src)) return 0;
		ServerPlayer player = src.getPlayerOrException();
		MinecraftServer server = src.getServer();
		BoardData data = BoardData.get(server);
		WorldBoard.remove(server, data); // 一个世界只有一面棋盘：先拆掉旧的
		Direction facing = player.getDirection();
		data.place(player.level().dimension().identifier().toString(),
			WorldBoard.originFor(player.blockPosition(), facing), facing);
		try {
			NativeNerdle.get();
		} catch (NerdleException e) {
			src.sendFailure(Component.literal(e.getMessage()));
			return 0;
		}
		WorldBoard.render(server, data);
		src.sendSuccess(() -> Component.literal("棋盘已放在你面前。" + (data.game() == null ? "输入 /nerdle new 开始。" : "")), true);
		return 1;
	}

	private static int removeBoard(CommandContext<CommandSourceStack> c) {
		if (!canBuild(c.getSource())) return 0;
		MinecraftServer server = c.getSource().getServer();
		BoardData data = BoardData.get(server);
		if (!data.placed()) {
			c.getSource().sendFailure(Component.literal("这个世界还没有棋盘。"));
			return 0;
		}
		WorldBoard.remove(server, data);
		data.unplace();
		c.getSource().sendSuccess(() -> Component.literal("棋盘已拆除（对局仍保留，可继续用命令玩）。"), true);
		return 1;
	}

	private static int refreshBoard(CommandContext<CommandSourceStack> c) {
		MinecraftServer server = c.getSource().getServer();
		WorldBoard.render(server, BoardData.get(server));
		c.getSource().sendSuccess(() -> Component.literal("棋盘已重绘。"), false);
		return 1;
	}

	/**
	 * 放置/拆除棋盘会改动方块：多人服务器需要 OP；单人世界（集成服务器）总是允许。
	 * 不能写成 requires：26.x 生成命令树时用的命令源没有服务器，而且被过滤掉的子命令玩家根本看不到。
	 */
	private static boolean canBuild(CommandSourceStack src) {
		if (Commands.hasPermission(Commands.LEVEL_GAMEMASTERS).test(src)) return true;
		if (src.getServer() != null && src.getServer().isSingleplayer()) return true;
		src.sendFailure(Component.literal("搭建或拆除棋盘需要 OP 权限（单人世界不受限制）。"));
		return false;
	}

	// ---------------------------------------------------------------- 文本

	static MutableComponent coloredRow(String row, byte[] colors) {
		MutableComponent m = Component.empty();
		for (int i = 0; i < row.length(); i++) {
			int color = WorldBoard.chatColor(colors[i]);
			m.append(Component.literal(GameState.display(row.charAt(i)) + " ").withColor(color).withStyle(ChatFormatting.BOLD));
		}
		return m;
	}

	private static MutableComponent suggest(String command, String label) {
		return Component.literal(label).withStyle(s -> s.withUnderlined(true)
			.withClickEvent(new ClickEvent.SuggestCommand(command))
			.withHoverEvent(new HoverEvent.ShowText(Component.literal("点击填入聊天栏"))));
	}

	private static void broadcast(MinecraftServer server, Component msg) {
		server.getPlayerList().broadcastSystemMessage(msg, false);
	}
}
