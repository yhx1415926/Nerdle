package cn.ustc.nerdle.mc;

/** C 核心返回的错误（code 为 nerdle.h 中的错误码，-1 表示加载等本地问题），消息为中文。 */
public final class NerdleException extends Exception {
	private final int code;

	public NerdleException(int code, String message) {
		super(message);
		this.code = code;
	}

	public int code() {
		return code;
	}
}
