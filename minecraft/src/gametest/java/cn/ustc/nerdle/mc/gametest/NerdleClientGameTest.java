package cn.ustc.nerdle.mc.gametest;

import java.util.List;

import com.mojang.blaze3d.platform.InputConstants;

import cn.ustc.nerdle.mc.BoardData;
import cn.ustc.nerdle.mc.GameState;
import cn.ustc.nerdle.mc.WorldBoard;
import cn.ustc.nerdle.mc.client.NerdleScreen;
import net.fabricmc.fabric.api.client.gametest.v1.FabricClientGameTest;
import net.fabricmc.fabric.api.client.gametest.v1.context.ClientGameTestContext;
import net.fabricmc.fabric.api.client.gametest.v1.context.TestServerContext;
import net.fabricmc.fabric.api.client.gametest.v1.context.TestSingleplayerContext;
import net.minecraft.client.input.InputQuirks;
import net.minecraft.client.input.KeyEvent;
import net.minecraft.core.BlockPos;
import net.minecraft.server.MinecraftServer;
import net.minecraft.world.entity.Entity;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.phys.AABB;

/** 在真实客户端里验证：/nerdle 命令、世界方块棋盘（方块颜色 + 文字实体）、存档字段，以及 GUI。 */
public final class NerdleClientGameTest implements FabricClientGameTest {
	@Override
	public void runTest(ClientGameTestContext ctx) {
		try (TestSingleplayerContext sp = ctx.worldBuilder().create()) {
			TestServerContext server = sp.getServer();
			ctx.waitTicks(40);

			// 面朝北站好，在面前搭棋盘
			server.runCommand("tp @p 0 ~ 0 180 0");
			ctx.waitTicks(5);
			// 与玩家在聊天栏输入完全相同的路径：客户端发送命令，服务端按玩家权限执行
			ctx.runOnClient(mc -> mc.player.connection.sendCommand("nerdle board create"));
			ctx.waitTicks(5);
			ctx.runOnClient(mc -> mc.player.connection.sendCommand("nerdle open 12+35-7=40"));
			server.waitFor(s -> BoardData.get(s).game() != null, 200);
			ctx.waitTicks(5);
			server.runOnServer(s -> {
				BoardData d = BoardData.get(s);
				check(d.placed(), "棋盘未放置");
				expectBlock(s, d, 0, 0, Blocks.CONCRETE.white());
				expectBlock(s, d, -1, -1, Blocks.POLISHED_BLACKSTONE);
				check(countDisplays(s, d) == 2, "新题后应只有标题与键盘 2 个文字实体，实际 " + countDisplays(s, d));
			});

			// 第 1 手：56+4-31=29 对 12+35-7=40
			ctx.runOnClient(mc -> mc.player.connection.sendCommand("nerdle guess 56+4-31=29"));
			ctx.waitTicks(5);
			server.runOnServer(s -> {
				BoardData d = BoardData.get(s);
				GameState g = d.game();
				check(g.rows().size() == 1 && g.status() == GameState.Status.PLAYING, "第 1 手状态不对");
				byte[] colors = g.colors().get(0);
				for (int c = 0; c < 10; c++) {
					Block want = colors[c] == 2 ? Blocks.CONCRETE.lime() : colors[c] == 1 ? Blocks.CONCRETE.purple() : Blocks.CONCRETE.gray();
					expectBlock(s, d, 0, c, want);
				}
				expectBlock(s, d, 1, 0, Blocks.CONCRETE.white());
				check(countDisplays(s, d) == 12, "1 行 10 个字符 + 标题 + 键盘应为 12 个文字实体，实际 " + countDisplays(s, d));
			});

			// 非法等式不消耗次数
			server.runCommand("nerdle guess 12+35-7=41");
			ctx.waitTicks(2);
			server.runOnServer(s -> check(BoardData.get(s).game().rows().size() == 1, "非法等式不应消耗次数"));

			// 交换律等价判胜
			server.runCommand("nerdle guess 35-7+12=40");
			ctx.waitTicks(5);
			server.runOnServer(s -> {
				GameState g = BoardData.get(s).game();
				check(g.status() == GameState.Status.WON && g.equivalentWin(), "应以交换律等价判胜");
			});

			// 退后几步看全棋盘并截图
			server.runCommand("tp @p 0 ~ 6 180 -12");
			ctx.waitTicks(60);
			System.out.println("[Nerdle 测试] 截图：" + ctx.takeScreenshot("nerdle-world-board"));

			// GUI：打开后自动出随机题，点“提示”再回车提交
			ctx.setScreen(NerdleScreen::new);
			ctx.waitTicks(40);
			// SDL3 下必须打开文本输入，否则真实键盘打不出字（typeChars 会绕过这一层，所以单独检查）
			boolean textInput = ctx.computeOnClient(mc -> {
				try {
					var f = mc.textInputManager().getClass().getDeclaredField("textInputEnabled");
					f.setAccessible(true);
					return f.getBoolean(mc.textInputManager());
				} catch (ReflectiveOperationException e) {
					throw new AssertionError(e);
				}
			});
			check(textInput, "GUI 打开后应开启文本输入");
			System.out.println("[Nerdle 测试] 截图：" + ctx.takeScreenshot("nerdle-gui-new"));
			ctx.clickScreenButton("提示");
			ctx.waitTicks(40);
			ctx.getInput().pressKey(InputConstants.KEY_RETURN);
			ctx.waitTicks(10);
			System.out.println("[Nerdle 测试] 截图：" + ctx.takeScreenshot("nerdle-gui-flipping"));
			ctx.waitTicks(30);
			ctx.getInput().typeChars("1+2=3");
			ctx.waitTicks(5);
			System.out.println("[Nerdle 测试] 截图：" + ctx.takeScreenshot("nerdle-gui-hint"));
			ctx.getInput().resizeWindow(1280, 720);
			ctx.waitTicks(10);
			System.out.println("[Nerdle 测试] 截图：" + ctx.takeScreenshot("nerdle-gui-720p"));

			// 清空当前行，把答案放进剪贴板，Ctrl/Cmd+V 粘贴后回车 → 猜中
			for (int i = 0; i < 10; i++) ctx.getInput().pressKey(InputConstants.KEY_BACKSPACE);
			String answer = ctx.computeOnClient(mc -> NerdleScreen.currentGame().puzzle().answer());
			ctx.runOnClient(mc -> mc.keyboardHandler.setClipboard(answer));
			// 测试输入模拟的按键不带修饰键位，这里直接发一个带平台快捷键修饰（mac 上是 Cmd）的 V
			ctx.runOnClient(mc -> mc.gui.screen().keyPressed(
				new KeyEvent(InputConstants.KEY_V, 'v', InputQuirks.EDIT_SHORTCUT_KEY_MODIFIER)));
			ctx.waitTicks(2);
			String pasted = ctx.computeOnClient(mc -> NerdleScreen.currentInput());
			check(pasted.equals(answer), "粘贴后当前行应为答案 " + answer + "，实际 " + pasted);
			ctx.getInput().pressKey(InputConstants.KEY_RETURN);
			ctx.waitTicks(5);
			GameState won = ctx.computeOnClient(mc -> NerdleScreen.currentGame());
			check(won.status() == GameState.Status.WON, "粘贴答案后应猜中");
			// 翻开期间回车不应开新题
			ctx.getInput().pressKey(InputConstants.KEY_RETURN);
			ctx.waitTicks(2);
			check(ctx.computeOnClient(mc -> NerdleScreen.currentGame()) == won, "翻开动画期间回车不应开新题");
			ctx.waitTicks(50);
			System.out.println("[Nerdle 测试] 截图：" + ctx.takeScreenshot("nerdle-gui-won"));

			// 结束后回车再来一局
			ctx.getInput().pressKey(InputConstants.KEY_RETURN);
			ctx.waitFor(mc -> NerdleScreen.currentGame() != won && NerdleScreen.currentGame() != null, 200);
			ctx.waitTicks(5);
			check(ctx.computeOnClient(mc -> NerdleScreen.currentGame().rows().isEmpty()), "新一局应没有猜测");

			// 再按 N 关闭（和原版背包按 E 一样），且不会立刻重新打开
			ctx.getInput().pressKey(InputConstants.KEY_N);
			ctx.waitTicks(5);
			check(ctx.computeOnClient(mc -> mc.gui.screen() == null), "再按 N 应关闭 Nerdle 窗口");
			ctx.setScreen(() -> null);

			// 拆除棋盘：方块和文字实体都应清掉
			ctx.runOnClient(mc -> mc.player.connection.sendCommand("nerdle board remove"));
			ctx.waitTicks(5);
			server.runOnServer(s -> {
				BoardData d = BoardData.get(s);
				check(!d.placed(), "拆除后应标记为未放置");
				expectBlock(s, d, 0, 0, Blocks.AIR);
				check(countDisplays(s, d) == 0, "拆除后不应残留文字实体");
			});
		}
		System.out.println("[Nerdle 测试] 全部通过");
	}

	private static void expectBlock(MinecraftServer s, BoardData d, int r, int c, Block want) {
		BlockPos p = WorldBoard.cell(d, r, c);
		Block got = WorldBoard.level(s, d).getBlockState(p).getBlock();
		check(got == want, "格子 (" + r + "," + c + ") 应为 " + want + "，实际 " + got);
	}

	private static int countDisplays(MinecraftServer s, BoardData d) {
		BlockPos a = WorldBoard.cell(d, -3, -3), b = WorldBoard.cell(d, WorldBoard.ROWS + 3, WorldBoard.COLS + 3);
		List<Entity> list = WorldBoard.level(s, d).getEntities((Entity) null, AABB.encapsulatingFullBlocks(a, b).inflate(4),
			e -> e.entityTags().contains(WorldBoard.TAG));
		return list.size();
	}

	private static void check(boolean ok, String message) {
		if (!ok) throw new AssertionError(message);
	}
}
