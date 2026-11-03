from pathlib import Path
import ctypes as C

import numpy as np
import pytest
import torch

from nerdle_ml import core, fit_f, neural, ppo, runtime, selfplay, value_iter
from nerdle_ml.export import MLP, numpy_forward, save_mlp, to_numpy_params


@pytest.fixture(autouse=True)
def fixed_seed():
    torch.manual_seed(7)
    torch.set_num_threads(1)


@pytest.mark.parametrize('inputs', [12, 48])
def test_export_matches_numpy_and_c_with_constant_features(tmp_path, inputs):
    rng = np.random.default_rng(3)
    training = rng.normal(size=(80, inputs)).astype(np.float32)
    training[:, 0] = 1.0
    model = MLP(inputs, (16, 8))
    model.set_normalization(training)
    path = tmp_path / 'network.bin'
    save_mlp(model, path)
    native = core.Model(path)
    values = training[:16].copy()
    values[:, 0] += 1e-6
    with torch.no_grad():
        expected = model(torch.from_numpy(values)).numpy()
    np.testing.assert_allclose(numpy_forward(to_numpy_params(model), values), expected, atol=2e-5, rtol=2e-4)
    np.testing.assert_allclose([native.evaluate(row) for row in values], expected, atol=2e-5, rtol=2e-4)
    native.close()
    with pytest.raises(RuntimeError):
        native.evaluate(values[0])


def test_invalid_models_and_binding_inputs_fail_cleanly(tmp_path):
    path = tmp_path / 'bad.bin'; path.write_bytes(b'not a model')
    with pytest.raises(ValueError): core.Model(path)
    with pytest.raises(ValueError): core.Dict(4)
    d = core.Dict.get(5)
    assert d.find('1+1=2') >= 0
    assert d.find('1+1=20') == -1
    assert d.find('wrong') == -1
    with pytest.raises(IndexError): d.syms(d.size)
    with pytest.raises(ValueError): core.Solver(d, core.Config(8))
    with pytest.raises(ValueError): core.bench(d, core.Config(5), np.zeros(0, np.uint32))


def test_validation_has_no_equivalent_training_answers():
    d = core.Dict.get(8)
    validation, training = runtime.answer_split(d, 80, 11, 300)
    assert len(validation) == 80 and len(training) == 300
    assert not set(map(d.cls, validation)) & set(map(d.cls, training))
    heldout = set(map(d.cls, runtime.heldout_answers(d, 0)))
    assert not heldout & (set(map(d.cls, validation)) | set(map(d.cls, training)))
    repeat = runtime.answer_split(d, 80, 11, 300)
    np.testing.assert_array_equal(validation, repeat[0]); np.testing.assert_array_equal(training, repeat[1])


def test_selfplay_reproducible_across_worker_counts_and_chunks():
    d = core.Dict.get(5)
    answers = d.sample(16, 9)
    spec = selfplay.PlaySpec(5, 'expected', epsilon=.5, min_n=1, seed=91)
    serial = selfplay.run(spec, answers, workers=1, chunk=3)
    parallel = selfplay.run(spec, answers, workers=2, chunk=5)
    for key in ('rows', 'n', 'remaining', 'features', 'steps'):
        np.testing.assert_array_equal(serial[key], parallel[key])
    assert np.isfinite(serial['features']).all()
    assert (serial['remaining'] >= 1).all()


def test_exploration_reuses_identical_root_scores(monkeypatch):
    calls = []
    original = core.Solver.suggest
    def counted(solver, k):
        if solver.rows() == 0: calls.append(k)
        return original(solver, k)
    monkeypatch.setattr(core.Solver, 'suggest', counted)
    d = core.Dict.get(5)
    result = selfplay.run(selfplay.PlaySpec(5, epsilon=1, seed=91), d.sample(16, 9), workers=1, chunk=3)
    assert len(calls) == 1
    assert (result['steps'] < 20).all()


def test_weighted_isotonic_curve_and_analytic_anchors():
    result = fit_f.isotonic(np.array([1., 4., 2., 5.]), np.array([1., 1., 3., 1.]))
    np.testing.assert_allclose(result, [1, 2.5, 2.5, 5])
    x, y, _ = fit_f.fit_curve(np.array([1, 2, 3, 4, 20, 30]), np.array([1, 1.5, 2, 2, 3, 3]))
    assert np.all(np.diff(x) > 0) and np.all(np.diff(y) >= 0)
    np.testing.assert_allclose(x[:2], [0, 1]); np.testing.assert_allclose(y[:2], [1, 1.5])


@pytest.mark.parametrize('length', [5, 6, 7, 8, 9, 10])
def test_neural_grammar_accepts_every_legal_target_prefix(length):
    d = core.Dict.get(length)
    for answer in d.sample(40, 81):
        symbols = d.syms(int(answer))
        for i, symbol in enumerate(symbols):
            assert symbol in neural.allowed(symbols[:i], length)


def test_neural_forward_and_masked_beam_have_valid_structure():
    model = neural.Guesser(5, d=16, layers=1, heads=2)
    target = core.str_to_syms('1+1=2')
    tensors = neural.make_batch([([], target)], 5, 'cpu')
    output = model(*tensors[:4])
    assert output.shape == (1, 5, 15) and torch.isfinite(output).all()
    proposals = neural.beam(model, [], 5, 4, 'cpu')
    assert proposals
    for score, symbols in proposals:
        assert np.isfinite(score) and len(symbols) == 5
        code = core.lib.nb_check((C.c_uint8 * 5)(*symbols), 5, 0, None, None)
        assert code in (0, 11)  # valid equation or arithmetic mismatch, never invalid grammar


def test_policy_masks_padding_and_trains_finite_gradients():
    model = MLP(12, (8,))
    features = torch.randn(3, 4, 12)
    counts = torch.tensor([1, 2, 4])
    logits = ppo.masked_logits(model, features, counts)
    assert (logits[0, 1:] < -1e8).all() and (logits[1, 2:] < -1e8).all()
    loss = torch.nn.functional.cross_entropy(logits, torch.zeros(3, dtype=torch.long))
    loss.backward()
    assert all(torch.isfinite(p.grad).all() for p in model.parameters())


def test_small_training_runs_publish_loadable_artifacts(tmp_path, monkeypatch):
    monkeypatch.setattr(core, 'DATA', tmp_path)
    monkeypatch.setattr(fit_f, 'DOCS', tmp_path / 'reports')
    monkeypatch.setattr(value_iter, 'DOCS', tmp_path / 'reports')
    monkeypatch.setattr(ppo, 'DOCS', tmp_path / 'reports')
    fit_f.main(['--len','5','--games','24','--eval','8','--rounds','1','--workers','1'])
    assert (tmp_path / 'curve5.learned.txt').exists()
    assert core.load_curve(tmp_path / 'curve5.learned.txt') is not None
    value_iter.main(['--len','5','--games','24','--eval','8','--iters','1','--epochs','2','--hidden','8','--workers','1','--device','cpu'])
    assert core.Model(tmp_path / 'value5.bin').inputs == 48
    ppo.main(['--len','5','--episodes','8','--eval','8','--rounds','1','--bc-episodes','8','--bc-epochs','2','--k','3','--epochs','1','--workers','1','--device','cpu'])
    assert core.Model(tmp_path / 'policy5.bin').inputs == 12
    import json
    for report in (tmp_path / 'reports').glob('*.json'):
        parsed = json.loads(report.read_text())
        assert parsed['split'] == 'equivalence-class-disjoint'


@pytest.mark.parametrize('main', [fit_f.main, value_iter.main, ppo.main, neural.main])
def test_training_rejects_empty_validation(main):
    with pytest.raises(SystemExit): main(['--eval','0'])
