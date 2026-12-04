package cn.ustc.nerdle.mc;

import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** 在后台线程调用 C 核心（建题库、求解可能耗时），不阻塞渲染线程或服务端 tick。 */
public final class NerdleService {
	private static final ExecutorService EXEC = Executors.newSingleThreadExecutor(r -> {
		Thread t = new Thread(r, "Nerdle-Native");
		t.setDaemon(true);
		return t;
	});

	@FunctionalInterface
	public interface Job<T> {
		T run(NativeNerdle n) throws NerdleException;
	}

	private NerdleService() {}

	public static <T> CompletableFuture<T> submit(Job<T> job) {
		return CompletableFuture.supplyAsync(() -> {
			try {
				return job.run(NativeNerdle.get());
			} catch (NerdleException e) {
				throw new CompletionException(e);
			}
		}, EXEC);
	}

	/** 把 CompletableFuture 的异常还原成给玩家看的中文说明。 */
	public static String message(Throwable t) {
		while (t instanceof CompletionException && t.getCause() != null) t = t.getCause();
		if (t instanceof NerdleException) return t.getMessage();
		return "内部错误：" + t;
	}
}
