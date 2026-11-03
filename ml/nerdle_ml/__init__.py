"""Nerdle 机器学习求解。

模块：
  core        libnerdle 的 ctypes 绑定（反馈、过滤、特征、基准都在 C 里）
  selfplay    多进程自对弈，记录局面与真实剩余步数
  fit_f       ML-1：拟合 3b1b 的 f(H) 曲线 → core/data/curveN.txt
  value_iter  ML-2：自对弈价值网络（拟合值迭代）→ core/data/valueN.bin
  ppo         ML-3：策略梯度（PPO）在前 K 个候选猜测中学会选择 → core/data/policyN.bin
  neural      ML-4：纯神经猜测器（不枚举），对照实验
  evaluate    在同一组题目上比较全部方案 → docs/data/ml_benchN.json
"""
