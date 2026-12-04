package cn.ustc.nerdle.mc;

import java.util.ArrayList;
import java.util.List;

import com.mojang.serialization.Codec;
import com.mojang.serialization.codecs.RecordCodecBuilder;

import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.resources.Identifier;
import net.minecraft.server.MinecraftServer;
import net.minecraft.world.level.saveddata.SavedData;
import net.minecraft.world.level.saveddata.SavedDataType;

/**
 * 世界里的 Nerdle：方块棋盘的位置与当前对局（存于主世界的 data/nerdle_board.dat）。
 * 只保存题目和猜测文本；颜色、胜负在读档后由 C 核心重放得到，不信任存档里的任何结果。
 */
public final class BoardData extends SavedData {
	public static final Codec<BoardData> CODEC = RecordCodecBuilder.create(i -> i.group(
		Codec.BOOL.optionalFieldOf("placed", false).forGetter(d -> d.placed),
		Codec.STRING.optionalFieldOf("dimension", "minecraft:overworld").forGetter(d -> d.dimension),
		BlockPos.CODEC.optionalFieldOf("origin", BlockPos.ZERO).forGetter(d -> d.origin),
		Direction.CODEC.optionalFieldOf("facing", Direction.NORTH).forGetter(d -> d.facing),
		Codec.STRING.optionalFieldOf("answer", "").forGetter(d -> d.answer),
		Codec.STRING.optionalFieldOf("share", "").forGetter(d -> d.share),
		Codec.STRING.optionalFieldOf("title", "").forGetter(d -> d.title),
		Codec.BOOL.optionalFieldOf("commutative", true).forGetter(d -> d.commutative),
		Codec.STRING.listOf().optionalFieldOf("rows", List.of()).forGetter(d -> d.rows)
	).apply(i, BoardData::new));

	public static final SavedDataType<BoardData> TYPE = new SavedDataType<>(
		Identifier.fromNamespaceAndPath(NerdleMod.MOD_ID, "board"), BoardData::new, CODEC, null);

	/** 棋盘是否已放置；origin 为左上角格子（观看者视角），facing 为观看者面对棋盘的方向。 */
	boolean placed;
	String dimension = "minecraft:overworld";
	BlockPos origin = BlockPos.ZERO;
	Direction facing = Direction.NORTH;
	String answer = "", share = "", title = "";
	boolean commutative = true;
	List<String> rows = new ArrayList<>();

	/** 由 rows 重放得到的对局；null 表示没有进行中的题或尚未重放。 */
	private transient GameState game;
	private transient boolean replayed;

	public BoardData() {}

	private BoardData(boolean placed, String dimension, BlockPos origin, Direction facing, String answer, String share,
		String title, boolean commutative, List<String> rows) {
		this.placed = placed;
		this.dimension = dimension;
		this.origin = origin;
		this.facing = facing.getAxis().isHorizontal() ? facing : Direction.NORTH;
		this.answer = answer;
		this.share = share;
		this.title = title;
		this.commutative = commutative;
		this.rows = new ArrayList<>(rows);
	}

	public static BoardData get(MinecraftServer server) {
		return server.overworld().getDataStorage().computeIfAbsent(TYPE);
	}

	/** 当前对局。第一次调用时按存档重放；存档损坏时丢弃对局并返回 null。 */
	public GameState game() {
		if (!replayed) {
			replayed = true;
			game = null;
			if (!answer.isEmpty()) {
				try {
					game = GameState.replay(NativeNerdle.get(), new NativeNerdle.Puzzle(answer, share, title), commutative, rows);
				} catch (NerdleException e) {
					NerdleMod.LOG.warn("Nerdle 存档中的对局无法恢复，已丢弃：{}", e.getMessage());
					answer = "";
					rows = new ArrayList<>();
					setDirty();
				}
			}
		}
		return game;
	}

	public void startGame(GameState g) {
		game = g;
		replayed = true;
		NativeNerdle.Puzzle p = g.puzzle();
		answer = p.answer();
		share = p.share();
		title = p.title();
		commutative = g.commutative();
		rows = new ArrayList<>(g.rows());
		setDirty();
	}

	/** 对局在外部（submit）改变后同步存档字段。 */
	public void syncRows() {
		if (game != null) rows = new ArrayList<>(game.rows());
		setDirty();
	}

	public boolean placed() {
		return placed;
	}

	public void place(String dimension, BlockPos origin, Direction facing) {
		this.placed = true;
		this.dimension = dimension;
		this.origin = origin;
		this.facing = facing;
		setDirty();
	}

	public void unplace() {
		placed = false;
		setDirty();
	}
}
