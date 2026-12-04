package cn.ustc.nerdle.mc;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import net.fabricmc.api.ModInitializer;
import net.fabricmc.fabric.api.command.v2.CommandRegistrationCallback;
import net.fabricmc.loader.api.FabricLoader;

/** 公共入口：设置本地库解压目录，注册 /nerdle 服务端命令（世界棋盘）。 */
public final class NerdleMod implements ModInitializer {
	public static final String MOD_ID = "nerdle";
	public static final Logger LOG = LoggerFactory.getLogger("Nerdle");

	@Override
	public void onInitialize() {
		NativeNerdle.install(FabricLoader.getInstance().getGameDir().resolve("nerdle"));
		CommandRegistrationCallback.EVENT.register((dispatcher, context, selection) -> NerdleCommands.register(dispatcher));
	}
}
