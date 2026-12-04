package cn.ustc.nerdle.mc.client;

import java.io.IOException;
import java.io.Reader;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.LocalDate;
import java.util.ArrayList;
import java.util.List;
import java.util.Properties;
import java.util.concurrent.ThreadLocalRandom;

import org.joml.Matrix3x2fStack;

import com.mojang.blaze3d.platform.InputConstants;

import cn.ustc.nerdle.mc.GameState;
import cn.ustc.nerdle.mc.NativeNerdle;
import cn.ustc.nerdle.mc.NerdleException;
import cn.ustc.nerdle.mc.NerdleMod;
import cn.ustc.nerdle.mc.NerdleService;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.Button;
import net.minecraft.client.gui.components.EditBox;
import net.minecraft.client.gui.components.Tooltip;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.client.input.CharacterEvent;
import net.minecraft.client.input.KeyEvent;
import net.minecraft.client.input.MouseButtonEvent;
import net.minecraft.client.renderer.RenderPipelines;
import net.minecraft.client.resources.sounds.SimpleSoundInstance;
import net.minecraft.core.Holder;
import net.minecraft.network.chat.Component;
import net.minecraft.resources.Identifier;
import net.minecraft.sounds.SoundEvent;
import net.minecraft.sounds.SoundEvents;
import net.minecraft.util.Util;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;

/**
 * 个人 GUI 版 Nerdle，外观仿原版容器界面：浅灰立体面板、物品槽式格子、混凝土色方块、原版按钮贴图与音效。
 * 对局只在本机，保存在 <游戏目录>/nerdle/gui.properties。
 */
public final class NerdleScreen extends Screen {
	// 原版容器配色（背包、箱子界面）
	private static final int PANEL = 0xFFC6C6C6, HIGHLIGHT = 0xFFFFFFFF, SHADE = 0xFF555555, EDGE = 0xFF000000,
		SLOT = 0xFF8B8B8B, SLOT_DARK = 0xFF373737, LABEL = 0xFF404040, WHITE = 0xFFFFFFFF, HOVER = 0x80FFFFFF;
	// 反馈颜色：黄绿 / 紫 / 灰（与世界棋盘的混凝土一致）
	private static final int GREEN = 0xFF5EA918, PURPLE = 0xFF8932B8, GRAY = 0xFF4C5256;
	// 状态行：原版深灰 / 深红 / 深绿 / 深蓝
	private static final int MSG_INFO = 0xFF404040, MSG_BAD = 0xFFAA0000, MSG_GOOD = 0xFF1E7B1E, MSG_HINT = 0xFF2A2AA8;

	// 当前行未填格子的淡色提亮、原版禁用按钮的文字灰
	private static final int CURRENT_ROW = 0x48FFFFFF, DISABLED_TEXT = 0xFFA0A0A0;

	private static final Identifier BUTTON = Identifier.withDefaultNamespace("widget/button"),
		BUTTON_HOVER = Identifier.withDefaultNamespace("widget/button_highlighted"),
		BUTTON_DISABLED = Identifier.withDefaultNamespace("widget/button_disabled");
	private static final String AGAIN_SUFFIX = " · 回车再来一局";
	private static final String[] DIFFICULTIES = {"任意", "简单", "普通", "困难"};
	private static final String DIGITS = "1234567890", OPS = "+-*/=";
	private static final int GAP = 2, HEADER = 22, PAD = 8;
	// 动画（毫秒）：逐格翻开、错误抖动、猜中后跳动
	private static final long FLIP_STEP = 110, FLIP_TIME = 220, SHAKE_TIME = 360, BOUNCE_STEP = 60, BOUNCE_TIME = 320;

	// 跨打开/关闭保留（本次游戏会话）
	private static GameState game;
	private static String input = "";
	private static int length = 10, difficulty = 0;
	private static boolean commutative = true, loaded;
	private static String message = "";
	private static int messageColor = MSG_INFO;
	// 动画状态：revealRow 为正在翻开的行（−1 表示无），revealSounds 为已播放音效的格数
	private static int revealRow = -1, revealSounds;
	private static long revealStart, shakeStart;
	private static boolean endSoundPlayed = true;
	// 结束语等整行翻完再显示，免得状态行先剧透胜负和答案
	private static String pendingMessage;
	private static int pendingColor;

	private final ItemStack icon = new ItemStack(Items.WRITABLE_BOOK);
	private boolean busy;
	private EditBox codeBox;
	private Button newButton, dailyButton, difficultyButton, lengthButton, commutativeButton, hintButton,
		openButton, copyButton, placeButton;

	// 布局（init 中计算）
	private int panelX, panelY, panelW, panelH, innerW, tile, gridX, gridY, msgY;
	private final List<Key> keys = new ArrayList<>();

	private record Key(int x, int y, int w, int h, String id, String label) {
		boolean hit(double mx, double my) {
			return mx >= x && mx < x + w && my >= y && my < y + h;
		}
	}

	public NerdleScreen() {
		super(Component.literal("Nerdle"));
	}

	private static int currentLength() {
		return game != null ? game.length() : length;
	}

	// ---------------------------------------------------------------- 布局

	@Override
	protected void init() {
		if (!loaded) {
			loaded = true;
			load();
		}
		int len = currentLength();
		int keyH = height >= 300 ? 18 : 16;
		int below = 4 + 20 + 2 + 20;                                  // 面板下方两行按钮
		int fixed = HEADER + 6 + (2 * keyH + GAP) + 16 + 4;           // 标题 + 间距 + 键盘 + 状态行 + 下边距
		int maxInner = Math.min(width - 16, 330) - 2 * PAD;
		int byHeight = (height - 8 - below - fixed) / GameState.MAX_ROWS - GAP;
		int byWidth = (maxInner + GAP) / len - GAP;
		tile = Math.max(10, Math.min(26, Math.min(byHeight, byWidth)));

		int gridW = len * (tile + GAP) - GAP;
		innerW = Math.min(maxInner, Math.max(gridW, 10 * 18 + 9 * GAP));
		panelW = innerW + 2 * PAD;
		int gridH = GameState.MAX_ROWS * (tile + GAP) - GAP;
		panelH = fixed + gridH;
		panelX = (width - panelW) / 2;
		panelY = Math.max(4, (height - panelH - below) / 2);
		gridX = panelX + PAD + (innerW - gridW) / 2;
		gridY = panelY + HEADER;

		int keysY = gridY + gridH + 6;
		layoutKeys(keysY, keyH);
		msgY = keysY + 2 * keyH + GAP + 5;

		int rowY1 = panelY + panelH + 4, rowY2 = rowY1 + 22;
		int rowW = Math.min(width - 8, Math.max(panelW, 330));
		int bw = (rowW - 5 * 3) / 6;
		int x0 = (width - (6 * bw + 5 * 3)) / 2;
		newButton = addRenderableWidget(button("新题", x0, rowY1, bw, "按当前长度与难度随机出一道题", this::newRandom));
		dailyButton = addRenderableWidget(button("每日一题", x0 + (bw + 3), rowY1, bw, "与终端版、macOS 版同一天同一题", this::newDaily));
		difficultyButton = addRenderableWidget(button(difficultyLabel(), x0 + 2 * (bw + 3), rowY1, bw,
			"随机题的结构难度：运算符个数、除法、先乘除后加减、重复字符", this::cycleDifficulty));
		lengthButton = addRenderableWidget(button(length + " 格", x0 + 3 * (bw + 3), rowY1, bw,
			"切换 10 格 / 8 格（Classic），立即出新题", this::cycleLength));
		commutativeButton = addRenderableWidget(button(commutativeLabel(), x0 + 4 * (bw + 3), rowY1, bw,
			"与答案只差加法项或乘法因子顺序也算猜中（新题生效）", this::toggleCommutative));
		hintButton = addRenderableWidget(button("提示", x0 + 5 * (bw + 3), rowY1, bw,
			"E4 期望步数求解器给出下一猜（开局走开局库），填入后按回车提交", this::hint));

		int codeW = rowW - 3 * (bw + 3);
		int x1 = (width - rowW) / 2;
		codeBox = new EditBox(font, x1 + 1, rowY2 + 1, codeW - 2, 18, Component.literal("题码或等式"));
		codeBox.setMaxLength(32);
		codeBox.setHint(Component.literal("NB- 题码或自定义等式"));
		addRenderableWidget(codeBox);
		openButton = addRenderableWidget(button("打开", x1 + codeW + 3, rowY2, bw, "打开分享码，或把一个等式设为题目", this::openCode));
		copyButton = addRenderableWidget(button("复制题码", x1 + codeW + 3 + (bw + 3), rowY2, bw, "复制当前题目的分享码", this::copyShare));
		placeButton = addRenderableWidget(button("放置棋盘", x1 + codeW + 3 + 2 * (bw + 3), rowY2, bw,
			"在你面前搭一面方块棋盘并放上当前题目（世界需开启作弊），之后用 /nerdle guess 猜", this::placeBoard));

		if (game == null && !busy) newRandom();
		else if (game == null) setMessage("正在准备题库…", MSG_INFO);
		refreshButtons();
	}

	/** 和原版一样，暂时不能用的按钮变灰（每帧刷新，状态变化无需逐处维护）。 */
	private void refreshButtons() {
		if (newButton == null) return;
		boolean idle = !busy;
		newButton.active = dailyButton.active = lengthButton.active = idle;
		openButton.active = idle && !codeBox.getValue().isBlank();
		hintButton.active = idle && game != null && !game.over();
		copyButton.active = game != null && !game.puzzle().share().isEmpty();
		placeButton.active = Minecraft.getInstance().player != null;
	}

	private Button button(String label, int x, int y, int w, String tip, Runnable action) {
		return Button.builder(Component.literal(label), b -> {
			action.run();
			setFocused(null); // 避免之后按回车再次触发按钮
		}).bounds(x, y, w, 20).tooltip(Tooltip.create(Component.literal(tip))).build();
	}

	/** 屏幕键盘与棋盘同宽：第一行 10 个数字，第二行“删除 | + − × ÷ = | 提交”按列对齐。 */
	private void layoutKeys(int y, int h) {
		keys.clear();
		int kw = (innerW - 9 * GAP) / 10;
		int x0 = panelX + PAD + (innerW - (10 * kw + 9 * GAP)) / 2;
		for (int i = 0; i < 10; i++) {
			String c = String.valueOf(DIGITS.charAt(i));
			keys.add(new Key(x0 + i * (kw + GAP), y, kw, h, c, c));
		}
		int y2 = y + h + GAP;
		keys.add(new Key(x0, y2, span(kw, 2), h, "back", "删除"));
		for (int i = 0; i < OPS.length(); i++) {
			char c = OPS.charAt(i);
			keys.add(new Key(x0 + (2 + i) * (kw + GAP), y2, kw, h, String.valueOf(c), GameState.display(c)));
		}
		keys.add(new Key(x0 + 7 * (kw + GAP), y2, span(kw, 3), h, "enter", "提交"));
	}

	private static int span(int kw, int columns) {
		return columns * kw + (columns - 1) * GAP;
	}

	// ---------------------------------------------------------------- 绘制

	@Override
	public void extractRenderState(GuiGraphicsExtractor g, int mouseX, int mouseY, float partial) {
		long now = Util.getMillis();
		drawPanel(g, panelX, panelY, panelW, panelH);

		g.item(icon, panelX + 5, panelY + 3);
		g.text(font, "Nerdle", panelX + 24, panelY + 8, LABEL, false);
		if (game != null) {
			String info = game.puzzle().title() + " · " + game.length() + " 格";
			int maxW = panelW - PAD - 24 - font.width("Nerdle") - 8;
			info = fit(info, maxW);
			g.text(font, info, panelX + panelW - PAD - font.width(info), panelY + 8, LABEL, false);
		}

		for (int r = 0; r < GameState.MAX_ROWS; r++) drawRow(g, r, now);
		for (Key k : keys) drawKey(g, k, k.hit(mouseX, mouseY), now);

		String msg;
		if (busy) {
			msg = "计算中" + ".".repeat(1 + (int) (now / 300 % 3)); // 原版风格的三点循环
		} else {
			msg = message;
			if (game != null && game.over() && revealDone(now) && pendingMessage == null
				&& font.width(msg + AGAIN_SUFFIX) <= innerW) msg += AGAIN_SUFFIX;
		}
		msg = fit(msg, innerW);
		g.text(font, msg, panelX + (panelW - font.width(msg)) / 2, msgY, busy ? MSG_INFO : messageColor, false);
		refreshButtons();
		super.extractRenderState(g, mouseX, mouseY, partial);
		tooltip(g, mouseX, mouseY, now);
	}

	/** 原版提示框：已翻开的格子说明颜色含义，键盘上的有色键与功能键说明状态或快捷键。 */
	private void tooltip(GuiGraphicsExtractor g, int mx, int my, long now) {
		if (game == null) return;
		String tip = null;
		int rows = game.rows().size();
		if (mx >= gridX && my >= gridY) {
			int c = (mx - gridX) / (tile + GAP), r = (my - gridY) / (tile + GAP);
			boolean inside = (mx - gridX) % (tile + GAP) < tile && (my - gridY) % (tile + GAP) < tile;
			if (inside && r < rows && c < game.length() && revealed(r, c, now)) tip = tileTip(r, c);
		}
		for (Key k : keys) {
			if (!k.hit(mx, my)) continue;
			tip = switch (k.id()) {
				case "back" -> "删除（退格）";
				case "enter" -> game.over() ? "再来一局（回车）" : "提交（回车）";
				default -> switch (shownKeyColor(k.id().charAt(0), now)) {
					case 3 -> k.label() + " · 已猜中至少一个位置";
					case 2 -> k.label() + " · 在答案中，位置未定";
					case 1 -> k.label() + " · 不在答案中";
					default -> null;
				};
			};
		}
		if (tip != null) g.setTooltipForNextFrame(font, Component.literal(tip), mx, my);
	}

	/** 灰格分两种：同一行里这个字符另有黄绿/紫格时，表示答案里没有更多这个字符。 */
	private static String tileTip(int r, int c) {
		String row = game.rows().get(r);
		byte[] colors = game.colors().get(r);
		char ch = row.charAt(c);
		String s = GameState.display(ch) + " · ";
		if (colors[c] == 2) return s + "位置正确";
		if (colors[c] == 1) return s + "在答案中，位置不对";
		for (int i = 0; i < row.length(); i++) {
			if (i != c && row.charAt(i) == ch && colors[i] > 0) return s + "答案里没有更多这个字符";
		}
		return s + "不在答案中";
	}

	/** 该格是否已翻过一半（颜色已经露出来）。 */
	private static boolean revealed(int r, int c, long now) {
		return r != revealRow || now - revealStart - c * FLIP_STEP >= FLIP_TIME / 2;
	}

	/** 最后一行（若正在翻开）是否已经翻完。 */
	private static boolean revealDone(long now) {
		return game == null || revealRow != game.rows().size() - 1
			|| now - revealStart >= game.length() * FLIP_STEP + FLIP_TIME;
	}

	private void drawRow(GuiGraphicsExtractor g, int r, long now) {
		int len = currentLength();
		int rows = game == null ? 0 : game.rows().size();
		boolean current = game != null && !game.over() && r == rows;
		int shake = 0;
		if (current && now - shakeStart < SHAKE_TIME) {
			double p = (now - shakeStart) / (double) SHAKE_TIME;
			shake = (int) Math.round(Math.sin(p * Math.PI * 6) * 3 * (1 - p));
		}
		for (int c = 0; c < len; c++) {
			int x = gridX + c * (tile + GAP) + shake, y = gridY + r * (tile + GAP);
			if (r < rows) {
				drawResult(g, r, c, x, y, now);
			} else {
				drawSlot(g, x, y, tile, tile);
				if (current) {
					if (c != input.length()) g.fill(x + 1, y + 1, x + tile - 1, y + tile - 1, CURRENT_ROW);
					if (c < input.length()) drawGlyph(g, GameState.display(input.charAt(c)), x, y, tile, tile, WHITE, true);
					if (c == input.length()) g.fill(x + 1, y + 1, x + tile - 1, y + tile - 1, HOVER);
				}
			}
		}
	}

	/** 已提交的格子：刚提交的一行逐格翻开（先压扁再展开），猜中后整行依次跳一下。 */
	private void drawResult(GuiGraphicsExtractor g, int r, int c, int x, int y, long now) {
		String ch = GameState.display(game.rows().get(r).charAt(c));
		int color = feedbackColor(game.colors().get(r)[c]);
		long t = r == revealRow ? now - revealStart - c * FLIP_STEP : Long.MAX_VALUE;
		if (t < 0) { // 还没轮到：保持输入时的样子
			drawSlot(g, x, y, tile, tile);
			drawGlyph(g, ch, x, y, tile, tile, WHITE, true);
			return;
		}
		boolean flipping = t < FLIP_TIME;
		float sy = flipping ? (float) Math.abs(Math.cos(t / (double) FLIP_TIME * Math.PI)) : 1f;
		int dy = 0;
		if (r == revealRow && game.status() == GameState.Status.WON && r == game.rows().size() - 1) {
			long b = now - revealStart - game.length() * FLIP_STEP - FLIP_TIME - c * BOUNCE_STEP;
			if (b > 0 && b < BOUNCE_TIME) dy = -(int) Math.round(Math.sin(b / (double) BOUNCE_TIME * Math.PI) * 4);
		}
		Matrix3x2fStack pose = g.pose();
		pose.pushMatrix();
		float cy = y + dy + tile / 2f;
		pose.translate(0, cy);
		pose.scale(1, Math.max(sy, 0.05f));
		pose.translate(0, -cy);
		if (flipping && t < FLIP_TIME / 2) drawSlot(g, x, y + dy, tile, tile);
		else drawBlock(g, x, y + dy, tile, tile, color);
		drawGlyph(g, ch, x, y + dy, tile, tile, WHITE, true);
		pose.popMatrix();
	}

	/** 没用过的键是原版按钮；不在答案里的键是原版禁用按钮（灰底灰字）；黄绿 / 紫键画成混凝土方块。 */
	private void drawKey(GuiGraphicsExtractor g, Key k, boolean hover, long now) {
		int state = k.id().length() == 1 ? shownKeyColor(k.id().charAt(0), now) : 0;
		int text = hover ? 0xFFFFFFA0 : WHITE; // 原版按钮悬停时文字变黄
		boolean shadow = true;
		if (state == 0) {
			g.blitSprite(RenderPipelines.GUI_TEXTURED, hover ? BUTTON_HOVER : BUTTON, k.x(), k.y(), k.w(), k.h());
		} else if (state == 1) {
			g.blitSprite(RenderPipelines.GUI_TEXTURED, BUTTON_DISABLED, k.x(), k.y(), k.w(), k.h());
			if (hover) g.outline(k.x(), k.y(), k.w(), k.h(), WHITE);
			text = DISABLED_TEXT;
			shadow = false;
		} else {
			drawBlock(g, k.x(), k.y(), k.w(), k.h(), feedbackColor(state - 1));
			if (hover) g.outline(k.x(), k.y(), k.w(), k.h(), WHITE);
		}
		String label = k.id().equals("enter") && game != null && game.over() ? "再来" : k.label();
		if (label.length() == 1) drawGlyph(g, label, k.x(), k.y(), k.w(), k.h(), text, false, shadow);
		else g.text(font, label, k.x() + (k.w() - font.width(label) + 1) / 2, k.y() + (k.h() - 7) / 2, text, true);
	}

	/** 键盘颜色（0 未用 1 灰 2 紫 3 绿）。正在翻开的那一行等翻完再计入，免得键盘提前泄露答案。 */
	private static int shownKeyColor(char ch, long now) {
		if (game == null) return 0;
		int rows = game.rows().size();
		boolean revealing = revealRow == rows - 1 && now - revealStart < game.length() * FLIP_STEP + FLIP_TIME;
		if (!revealing) return game.keyColor(ch);
		int best = 0;
		for (int r = 0; r < rows - 1; r++) {
			String row = game.rows().get(r);
			for (int c = 0; c < row.length(); c++) {
				if (row.charAt(c) == ch) best = Math.max(best, game.colors().get(r)[c] + 1);
			}
		}
		return best;
	}

	private static int feedbackColor(int color) {
		return color == 2 ? GREEN : color == 1 ? PURPLE : GRAY;
	}

	/** 原版容器面板：黑色描边（切角）、左上白色高光、右下深灰阴影。 */
	private static void drawPanel(GuiGraphicsExtractor g, int x, int y, int w, int h) {
		g.fill(x + 1, y, x + w - 1, y + h, EDGE);
		g.fill(x, y + 1, x + w, y + h - 1, EDGE);
		g.fill(x + 1, y + 1, x + w - 1, y + h - 1, PANEL);
		g.fill(x + 1, y + 1, x + w - 2, y + 3, HIGHLIGHT);
		g.fill(x + 1, y + 3, x + 3, y + h - 2, HIGHLIGHT);
		g.fill(x + 3, y + h - 3, x + w - 1, y + h - 1, SHADE);
		g.fill(x + w - 3, y + 2, x + w - 1, y + h - 3, SHADE);
	}

	/** 物品槽：左上暗边、右下亮边。 */
	private static void drawSlot(GuiGraphicsExtractor g, int x, int y, int w, int h) {
		g.fill(x, y, x + w, y + h, SLOT);
		g.fill(x, y, x + w - 1, y + 1, SLOT_DARK);
		g.fill(x, y, x + 1, y + h - 1, SLOT_DARK);
		g.fill(x + 1, y + h - 1, x + w, y + h, HIGHLIGHT);
		g.fill(x + w - 1, y + 1, x + w, y + h, HIGHLIGHT);
	}

	/** 方块：纯色加左上亮边、右下暗边，像一块混凝土。 */
	private static void drawBlock(GuiGraphicsExtractor g, int x, int y, int w, int h, int color) {
		int light = mix(color, 0xFFFFFFFF, 0.3f), dark = mix(color, 0xFF000000, 0.4f);
		g.fill(x, y, x + w, y + h, color);
		g.fill(x, y, x + w - 1, y + 1, light);
		g.fill(x, y, x + 1, y + h - 1, light);
		g.fill(x + 1, y + h - 1, x + w, y + h, dark);
		g.fill(x + w - 1, y + 1, x + w, y + h, dark);
	}

	private static int mix(int a, int b, float t) {
		int r = Math.round(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
		int gg = Math.round(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
		int bl = Math.round((a & 255) * (1 - t) + (b & 255) * t);
		return 0xFF000000 | r << 16 | gg << 8 | bl;
	}

	/** 单个字符在矩形中精确居中：字形宽 = width−1（去掉字间距），数字与运算符高 7 像素。格子够大时放大两倍。 */
	private void drawGlyph(GuiGraphicsExtractor g, String s, int x, int y, int w, int h, int color, boolean allowScale) {
		drawGlyph(g, s, x, y, w, h, color, allowScale, true);
	}

	private void drawGlyph(GuiGraphicsExtractor g, String s, int x, int y, int w, int h, int color, boolean allowScale,
		boolean shadow) {
		int scale = allowScale && Math.min(w, h) >= 20 ? 2 : 1;
		float gw = (font.width(s) - 1) * scale, gh = 7f * scale;
		Matrix3x2fStack pose = g.pose();
		pose.pushMatrix();
		pose.translate(Math.round(x + (w - gw) / 2f), Math.round(y + (h - gh) / 2f));
		pose.scale(scale, scale);
		g.text(font, s, 0, 0, color, shadow);
		pose.popMatrix();
	}

	private String fit(String s, int maxW) {
		if (font.width(s) <= maxW) return s;
		while (!s.isEmpty() && font.width(s + "…") > maxW) s = s.substring(0, s.length() - 1);
		return s + "…";
	}

	// ---------------------------------------------------------------- 输入

	private boolean typingCode() {
		return codeBox != null && codeBox.isFocused();
	}

	@Override
	public boolean charTyped(CharacterEvent e) {
		if (typingCode()) return super.charTyped(e);
		char c = mapChar(e.codepoint());
		if (c != 0) {
			type(String.valueOf(c));
			return true;
		}
		return super.charTyped(e);
	}

	static char mapChar(int cp) {
		if (cp >= '0' && cp <= '9') return (char) cp;
		if (cp >= 0xFF10 && cp <= 0xFF19) return (char) ('0' + cp - 0xFF10); // 全角数字
		return switch (cp) {
			case '+', 0xFF0B -> '+';
			case '-', '−', 0xFF0D, '—', '–' -> '-';
			case '*', 'x', 'X', '×', 0xFF0A -> '*';
			case '/', ':', '÷', 0xFF0F, 0xFF1A, '、' -> '/';
			case '=', 0xFF1D -> '=';
			default -> 0;
		};
	}

	@Override
	public boolean keyPressed(KeyEvent e) {
		boolean enter = e.key() == InputConstants.KEY_RETURN || e.key() == InputConstants.KEY_NUMPADENTER;
		if (!typingCode()) {
			if (NerdleClient.openKey().matches(e)) { // 和原版背包按 E 一样，再按一次打开键就关闭
				onClose();
				return true;
			}
			if (e.isPaste()) {
				paste();
				return true;
			}
			if (e.key() == InputConstants.KEY_BACKSPACE) {
				type("back");
				return true;
			}
			if (enter) {
				type("enter");
				return true;
			}
		} else if (enter) {
			openCode();
			return true;
		}
		return super.keyPressed(e);
	}

	@Override
	public boolean mouseClicked(MouseButtonEvent e, boolean doubleClick) {
		if (super.mouseClicked(e, doubleClick)) return true;
		if (e.button() == 0) {
			for (Key k : keys) {
				if (k.hit(e.x(), e.y())) {
					setFocused(null);
					play(SoundEvents.UI_BUTTON_CLICK, 1f);
					type(k.id());
					return true;
				}
			}
		}
		setFocused(null);
		return false;
	}

	/**
	 * 26.x 改用 SDL3：只有调用 startTextInput 时窗口才会收到字符（原版只有输入框获得焦点时才打开）。
	 * 棋盘本身没有输入框，所以在输入框未聚焦时保持文本输入开启；startTextInput 是幂等的。
	 * 同时在这里按翻开进度播放每格的音效。
	 */
	@Override
	public void tick() {
		super.tick();
		if (!typingCode()) Minecraft.getInstance().textInputManager().startTextInput(this);
		revealSounds(Util.getMillis());
	}

	@Override
	public void removed() {
		Minecraft.getInstance().textInputManager().stopTextInput(this);
		super.removed();
	}

	private void type(String id) {
		if (game == null || busy) return;
		if (game.over()) {
			// 结束后回车再来一局；等最后一行翻完，免得连按回车跳过动画
			if (id.equals("enter") && revealDone(Util.getMillis())) newRandom();
			return;
		}
		switch (id) {
			case "back" -> {
				if (!input.isEmpty()) input = input.substring(0, input.length() - 1);
			}
			case "enter" -> submit();
			default -> {
				if (input.length() < game.length()) input += id;
			}
		}
	}

	/** Ctrl/Cmd+V：剪贴板里的等式逐字过一遍 mapChar，接在当前输入后面，最多填满一行。 */
	private void paste() {
		if (game == null || game.over() || busy) return;
		String clip = Minecraft.getInstance().keyboardHandler.getClipboard();
		StringBuilder b = new StringBuilder(input);
		clip.codePoints().forEach(cp -> {
			char c = mapChar(cp);
			if (c != 0 && b.length() < game.length()) b.append(c);
		});
		if (b.length() == input.length()) {
			setMessage("剪贴板里没有可用的等式字符。", MSG_BAD);
			return;
		}
		input = b.toString();
	}

	/** 测试用：当前对局与输入行。 */
	public static GameState currentGame() {
		return game;
	}

	public static String currentInput() {
		return input;
	}

	// ---------------------------------------------------------------- 音效

	private static void play(Holder<SoundEvent> sound, float pitch) {
		Minecraft.getInstance().getSoundManager().play(SimpleSoundInstance.forUI(sound, pitch));
	}

	private static void play(SoundEvent sound, float pitch) {
		Minecraft.getInstance().getSoundManager().play(SimpleSoundInstance.forUI(sound, pitch));
	}

	/** 每格翻到一半时响一声：绿=铃，紫=钟琴，灰=鼓点；整行翻完后胜利升级音、失败低音。 */
	private static void revealSounds(long now) {
		if (game == null || revealRow < 0 || revealRow >= game.rows().size()) return;
		int len = game.length();
		long t = now - revealStart - FLIP_TIME / 2;
		int due = t < 0 ? 0 : (int) Math.min(len, t / FLIP_STEP + 1);
		byte[] colors = game.colors().get(revealRow);
		while (revealSounds < due) {
			int c = revealSounds++;
			switch (colors[c]) {
				case 2 -> play(SoundEvents.NOTE_BLOCK_PLING, 0.8f + 0.06f * c);
				case 1 -> play(SoundEvents.NOTE_BLOCK_CHIME, 1.0f);
				default -> play(SoundEvents.NOTE_BLOCK_HAT, 0.8f);
			}
		}
		if (revealSounds == len && !endSoundPlayed) {
			endSoundPlayed = true;
			if (pendingMessage != null) {
				setMessage(pendingMessage, pendingColor);
				pendingMessage = null;
			}
			if (game.status() == GameState.Status.WON) play(SoundEvents.PLAYER_LEVELUP, 1f);
			else if (game.status() == GameState.Status.LOST) play(SoundEvents.NOTE_BLOCK_BASS, 0.5f);
		}
	}

	private static void reject(String why) {
		setMessage(why, MSG_BAD);
		shakeStart = Util.getMillis();
		play(SoundEvents.VILLAGER_NO, 1f);
	}

	// ---------------------------------------------------------------- 动作

	private void submit() {
		if (input.length() < game.length()) {
			reject("需要 " + game.length() + " 个字符。");
			return;
		}
		try {
			// 只计算反馈，不需要题库，直接在渲染线程执行
			game.submit(NativeNerdle.get(), input);
			input = "";
			revealRow = game.rows().size() - 1;
			revealStart = Util.getMillis();
			revealSounds = 0;
			endSoundPlayed = false;
			if (game.over()) {
				// 胜负和答案等翻完再显示（revealSounds 里取出），翻开期间只显示第几次
				pendingMessage = game.resultText();
				pendingColor = game.status() == GameState.Status.WON ? MSG_GOOD : MSG_BAD;
				setMessage("第 " + game.rows().size() + "/" + GameState.MAX_ROWS + " 次", MSG_INFO);
			} else {
				setMessage(game.resultText(), MSG_INFO);
			}
			save();
		} catch (NerdleException ex) {
			reject(ex.getMessage());
		}
	}

	private void newRandom() {
		int len = length, diff = difficulty;
		long seed = ThreadLocalRandom.current().nextLong() | 1;
		startPuzzle(n -> n.random(len, diff, seed));
	}

	private void newDaily() {
		int len = length;
		LocalDate today = LocalDate.now();
		startPuzzle(n -> n.daily(len, today));
	}

	private void openCode() {
		String code = codeBox.getValue().trim();
		if (code.isEmpty()) {
			setMessage("在下方输入 NB- 题码或一个等式。", MSG_BAD);
			return;
		}
		startPuzzle(n -> n.open(code));
	}

	private void startPuzzle(NerdleService.Job<NativeNerdle.Puzzle> job) {
		if (busy) return;
		busy = true;
		NerdleService.submit(job).whenComplete((p, t) -> Minecraft.getInstance().execute(() -> {
			busy = false;
			if (t != null) {
				setMessage(NerdleService.message(t), MSG_BAD);
				return;
			}
			game = new GameState(p, commutative);
			input = "";
			revealRow = -1;
			pendingMessage = null;
			if (codeBox != null) codeBox.setValue("");
			setMessage(p.length() + " 格，6 次机会，直接用键盘输入。", MSG_INFO);
			save();
			rebuildWidgets();
		}));
		setMessage("正在准备题库…", MSG_INFO);
	}

	private void hint() {
		if (game == null || game.over() || busy) return;
		busy = true;
		GameState g = game;
		List<String> rows = List.copyOf(g.rows());
		List<byte[]> colors = List.copyOf(g.colors());
		NerdleService.submit(n -> n.hint(g.length(), NativeNerdle.STRAT_EXPECTED, g.commutative(), rows, colors))
			.whenComplete((h, t) -> Minecraft.getInstance().execute(() -> {
				busy = false;
				if (t != null) {
					setMessage(NerdleService.message(t), MSG_BAD);
					return;
				}
				if (game != g || g.rows().size() != rows.size()) return; // 期间局面已变
				input = h.guess();
				setMessage(String.format("提示：剩 %d 个候选，信息量 %.2f bit，回车提交", h.candidates(), h.entropy()), MSG_HINT);
			}));
	}

	private void placeBoard() {
		Minecraft mc = Minecraft.getInstance();
		if (mc.player == null) return;
		mc.player.connection.sendCommand("nerdle board create");
		if (game != null && !game.puzzle().share().isEmpty()) mc.player.connection.sendCommand("nerdle open " + game.puzzle().share());
		onClose();
	}

	private void copyShare() {
		if (game == null) return;
		Minecraft.getInstance().keyboardHandler.setClipboard(game.puzzle().share());
		setMessage("已复制题码 " + game.puzzle().share(), MSG_INFO);
	}

	private void cycleDifficulty() {
		difficulty = (difficulty + 1) % DIFFICULTIES.length;
		difficultyButton.setMessage(Component.literal(difficultyLabel()));
		setMessage("新题生效：难度" + DIFFICULTIES[difficulty], MSG_INFO);
		save();
	}

	private void cycleLength() {
		length = length == 10 ? 8 : 10;
		lengthButton.setMessage(Component.literal(length + " 格"));
		newRandom();
	}

	private void toggleCommutative() {
		commutative = !commutative;
		commutativeButton.setMessage(Component.literal(commutativeLabel()));
		setMessage("新题生效：交换律等价判胜" + (commutative ? "开" : "关"), MSG_INFO);
		save();
	}

	private static String difficultyLabel() {
		return "难度：" + DIFFICULTIES[difficulty];
	}

	private static String commutativeLabel() {
		return "交换律：" + (commutative ? "开" : "关");
	}

	private static void setMessage(String m, int color) {
		message = m;
		messageColor = color;
	}

	@Override
	public boolean isPauseScreen() {
		return false;
	}

	// ---------------------------------------------------------------- 保存

	private static Path file() {
		return Minecraft.getInstance().gameDirectory.toPath().resolve("nerdle").resolve("gui.properties");
	}

	private static void save() {
		Properties p = new Properties();
		p.setProperty("length", String.valueOf(length));
		p.setProperty("difficulty", String.valueOf(difficulty));
		p.setProperty("commutative", String.valueOf(commutative));
		if (game != null) {
			p.setProperty("answer", game.puzzle().answer());
			p.setProperty("share", game.puzzle().share());
			p.setProperty("title", game.puzzle().title());
			p.setProperty("gameCommutative", String.valueOf(game.commutative()));
			p.setProperty("rows", String.join(",", game.rows()));
		}
		try {
			Files.createDirectories(file().getParent());
			try (Writer w = Files.newBufferedWriter(file(), StandardCharsets.UTF_8)) {
				p.store(w, "Nerdle GUI");
			}
		} catch (IOException e) {
			NerdleMod.LOG.warn("无法保存 Nerdle GUI 对局：{}", e.toString());
		}
	}

	/** 读档后逐行重放，颜色与胜负由 C 核心重算。 */
	private static void load() {
		Path f = file();
		if (!Files.exists(f)) return;
		Properties p = new Properties();
		try (Reader r = Files.newBufferedReader(f, StandardCharsets.UTF_8)) {
			p.load(r);
			length = Integer.parseInt(p.getProperty("length", "10")) == 8 ? 8 : 10;
			difficulty = Math.floorMod(Integer.parseInt(p.getProperty("difficulty", "0")), DIFFICULTIES.length);
			commutative = Boolean.parseBoolean(p.getProperty("commutative", "true"));
			String answer = p.getProperty("answer", "");
			if (!answer.isEmpty()) {
				String rows = p.getProperty("rows", "");
				game = GameState.replay(NativeNerdle.get(),
					new NativeNerdle.Puzzle(answer, p.getProperty("share", ""), p.getProperty("title", "继续上局")),
					Boolean.parseBoolean(p.getProperty("gameCommutative", "true")),
					rows.isEmpty() ? List.of() : List.of(rows.split(",")));
				setMessage(game.over() ? game.resultText() : "继续上次的对局：" + game.resultText(), MSG_INFO);
			}
		} catch (IOException | RuntimeException | NerdleException e) {
			game = null;
			setMessage(e instanceof NerdleException ? e.getMessage() : "上次的对局无法恢复，已开新题。", MSG_BAD);
		}
	}
}
