package cn.ustc.nerdle.mc.client;

import com.mojang.blaze3d.platform.InputConstants;

import cn.ustc.nerdle.mc.NerdleMod;
import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.fabric.api.client.command.v2.ClientCommandRegistrationCallback;
import net.fabricmc.fabric.api.client.command.v2.ClientCommands;
import net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientTickEvents;
import net.fabricmc.fabric.api.client.keymapping.v1.KeyMappingHelper;
import net.minecraft.client.KeyMapping;
import net.minecraft.client.Minecraft;
import net.minecraft.resources.Identifier;

/** 客户端入口：按 N（可在“按键绑定”里改）或输入 /nerdlegui 打开 GUI 版。 */
public final class NerdleClient implements ClientModInitializer {
	private static KeyMapping openKey;
	private static boolean openRequested;

	@Override
	public void onInitializeClient() {
		KeyMapping.Category category = KeyMapping.Category.register(Identifier.fromNamespaceAndPath(NerdleMod.MOD_ID, "main"));
		openKey = KeyMappingHelper.registerKeyMapping(new KeyMapping("key.nerdle.open", InputConstants.KEY_N, category));

		ClientCommandRegistrationCallback.EVENT.register((dispatcher, context) ->
			dispatcher.register(ClientCommands.literal("nerdlegui").executes(c -> {
				openRequested = true; // 聊天框关闭后的下一 tick 再打开
				return 1;
			})));

		ClientTickEvents.END_CLIENT_TICK.register(NerdleClient::tick);
	}

	/** 打开键（NerdleScreen 里再按一次即关闭）。 */
	static KeyMapping openKey() {
		return openKey;
	}

	private static void tick(Minecraft client) {
		while (openKey.consumeClick()) {
			if (client.gui.screen() == null) openRequested = true;
		}
		if (openRequested && client.gui.screen() == null) {
			openRequested = false;
			client.gui.setScreen(new NerdleScreen());
		}
	}
}
