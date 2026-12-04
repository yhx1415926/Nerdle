package cn.ustc.nerdle.mc;

import java.util.List;
import java.util.Locale;

import net.minecraft.commands.CommandSourceStack;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.registries.Registries;
import net.minecraft.resources.Identifier;
import net.minecraft.resources.ResourceKey;
import net.minecraft.server.MinecraftServer;
import net.minecraft.server.level.ServerLevel;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;

/**
 * 世界中的方块棋盘：10 列 × 6 行混凝土，四周一圈磨制黑石边框；
 * 字符、标题和键盘颜色用 text_display 实体显示在方块正面。
 */
public final class WorldBoard {
	public static final int COLS = 10;
	public static final int ROWS = GameState.MAX_ROWS;
	public static final String TAG = "nerdle_board";

	private static final int TEXT_LIGHT = 0xFFFFFF;
	private static final String GREEN = "#39725B", PURPLE = "#B07FC4", ABSENT = "#7A847E", UNUSED = "#DCE3D9";

	private WorldBoard() {}

	public static Direction right(Direction facing) {
		return facing.getClockWise();
	}

	/** 第 r 行第 c 列（r、c 可为 −1 或越界，用于边框）。 */
	public static BlockPos cell(BoardData d, int r, int c) {
		return d.origin.relative(right(d.facing), c).below(r);
	}

	/** 玩家面前 4 格处放棋盘：棋盘水平居中于视线，底边框与脚同高。 */
	public static BlockPos originFor(BlockPos feet, Direction facing) {
		return feet.relative(facing, 4).relative(right(facing), -COLS / 2).above(ROWS);
	}

	public static ServerLevel level(MinecraftServer server, BoardData d) {
		ServerLevel l = server.getLevel(ResourceKey.create(Registries.DIMENSION, Identifier.parse(d.dimension)));
		return l != null ? l : server.overworld();
	}

	// ---------------------------------------------------------------- 绘制

	public static void render(MinecraftServer server, BoardData d) {
		ServerLevel level = level(server, d);
		CommandSourceStack src = source(server, level);
		killDisplays(server, src);
		if (!d.placed()) return;

		GameState g = d.game();
		int len = g == null ? COLS : g.length();
		BlockState frame = Blocks.POLISHED_BLACKSTONE.defaultBlockState();
		for (int r = -1; r <= ROWS; r++) {
			for (int c = -1; c <= COLS; c++) {
				BlockPos p = cell(d, r, c);
				boolean inside = r >= 0 && r < ROWS && c >= 0 && c < len;
				level.setBlock(p, inside ? cellBlock(g, r, c).defaultBlockState() : frame, Block.UPDATE_ALL);
			}
		}

		if (g != null) {
			List<String> rows = g.rows();
			for (int r = 0; r < rows.size(); r++) {
				String row = rows.get(r);
				for (int c = 0; c < row.length(); c++) {
					text(server, src, d, cell(d, r, c), 0.2, 2.6, plain(GameState.display(row.charAt(c)), TEXT_LIGHT, true));
				}
			}
		}

		String status = g == null ? "Nerdle · 输入 /nerdle new 开始" : g.puzzle().title() + " · " + g.resultText();
		text(server, src, d, cell(d, -1, COLS / 2), 0.3, 1.5,
			plain(status, 0xFFFFFF, false), -0.5);
		if (g != null) {
			text(server, src, d, cell(d, ROWS, COLS / 2), 0.3, 1.6, keys(g), -0.5);
		}
	}

	private static Block cellBlock(GameState g, int r, int c) {
		if (g == null || r >= g.rows().size()) return Blocks.CONCRETE.white();
		return switch (g.colors().get(r)[c]) {
			case 2 -> Blocks.CONCRETE.lime();
			case 1 -> Blocks.CONCRETE.purple();
			default -> Blocks.CONCRETE.gray();
		};
	}

	public static void remove(MinecraftServer server, BoardData d) {
		ServerLevel level = level(server, d);
		killDisplays(server, source(server, level));
		if (!d.placed()) return;
		for (int r = -1; r <= ROWS; r++)
			for (int c = -1; c <= COLS; c++) level.setBlock(cell(d, r, c), Blocks.AIR.defaultBlockState(), Block.UPDATE_ALL);
	}

	public static void sound(MinecraftServer server, BoardData d, String sound, float pitch) {
		if (!d.placed()) return;
		ServerLevel level = level(server, d);
		BlockPos p = cell(d, ROWS / 2, COLS / 2);
		run(server, source(server, level), String.format(Locale.ROOT, "playsound %s block @a %d %d %d 1 %.2f",
			sound, p.getX(), p.getY(), p.getZ(), pitch));
	}

	// ---------------------------------------------------------------- text_display

	private static CommandSourceStack source(MinecraftServer server, ServerLevel level) {
		return server.createCommandSourceStack().withSuppressedOutput().withLevel(level);
	}

	private static void run(MinecraftServer server, CommandSourceStack src, String cmd) {
		server.getCommands().performPrefixedCommand(src, cmd);
	}

	private static void killDisplays(MinecraftServer server, CommandSourceStack src) {
		run(server, src, "kill @e[type=minecraft:text_display,tag=" + TAG + "]");
	}

	private static void text(MinecraftServer server, CommandSourceStack src, BoardData d, BlockPos block, double y,
		double scale, String component) {
		text(server, src, d, block, y, scale, component, 0);
	}

	/** 在 block 朝向观看者的那一面贴一段文字。dx 为沿棋盘水平方向（向右）的额外偏移。 */
	private static void text(MinecraftServer server, CommandSourceStack src, BoardData d, BlockPos block, double y,
		double scale, String component, double dx) {
		Direction f = d.facing, r = right(f);
		double x = block.getX() + 0.5 - f.getStepX() * 0.52 + r.getStepX() * dx;
		double z = block.getZ() + 0.5 - f.getStepZ() * 0.52 + r.getStepZ() * dx;
		float yaw = f.getOpposite().toYRot();
		String s = String.format(Locale.ROOT, "%.3f", scale);
		run(server, src, String.format(Locale.ROOT,
			"summon minecraft:text_display %.3f %.3f %.3f {Tags:[\"%s\"],Rotation:[%.1ff,0f],billboard:\"fixed\","
				+ "background:0,line_width:1000,text:%s,transformation:{left_rotation:[0f,0f,0f,1f],"
				+ "right_rotation:[0f,0f,0f,1f],translation:[0f,0f,0f],scale:[%sf,%sf,%sf]}}",
			x, block.getY() + y, z, TAG, yaw, component, s, s, s));
	}

	private static String plain(String text, int color, boolean bold) {
		return String.format(Locale.ROOT, "{text:%s,color:\"#%06X\"%s}", quote(text), color, bold ? ",bold:true" : "");
	}

	/** 键盘：15 个符号按已知颜色着色。 */
	private static String keys(GameState g) {
		StringBuilder b = new StringBuilder("[\"\"");
		for (char ch : GameState.SYMBOLS.toCharArray()) {
			String color = switch (g.keyColor(ch)) {
				case 3 -> GREEN;
				case 2 -> PURPLE;
				case 1 -> ABSENT;
				default -> UNUSED;
			};
			b.append(",{text:").append(quote(GameState.display(ch) + " ")).append(",color:\"").append(color)
				.append("\",bold:true}");
		}
		return b.append(']').toString();
	}

	private static String quote(String s) {
		return '"' + s.replace("\\", "\\\\").replace("\"", "\\\"") + '"';
	}

	/** 给聊天栏用的十六进制颜色（与棋盘一致）。 */
	public static int chatColor(int color) {
		return switch (color) {
			case 2 -> 0x55C78A;
			case 1 -> 0xC48FD8;
			default -> 0x8A948E;
		};
	}
}
