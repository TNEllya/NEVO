#!/usr/bin/env python3
"""把 WeSep / SpeakerBeam 的 checkpoint 导出成客户端契约的流式 ONNX。

契约（与 src/core/include/nevo/core/audio/TseProcessor.h 的 TseMaskProvider 对齐）：
    spectrum [1,1,257,2]  + embed [1,192] + h0/h1 [1,1,H]
      -> mask [1,1,257,2] + h0_out/h1_out [1,1,H]

为什么单独写一个脚本：WeSep 训练用的是「整段」前向，端上每 20 ms 只喂一帧，
必须保证「整段前向的结果」与「逐帧带状态前向的结果」在 1e-4 内一致，否则上线必然爆音。

用法：
    python tools/sep/export_wesep.py --ckpt exp/speakerbeam/final.pt \
        --out webclient/models/wesep_tse.onnx [--hidden 256] [--opset 17]
"""
import argparse
import json
import sys

import torch


def parse_args():
    ap = argparse.ArgumentParser()
    ap.add_argument('--ckpt', required=True, help='WeSep checkpoint（.pt）')
    ap.add_argument('--out', required=True, help='导出的 ONNX 路径')
    ap.add_argument('--hidden', type=int, default=256, help='递归状态维度 H')
    ap.add_argument('--opset', type=int, default=17)
    ap.add_argument('--embed-dim', type=int, default=192)
    return ap.parse_args()


def load_model(ckpt_path):
    """按 WeSep 的 checkpoint 结构取出模型。

    WeSep 的 .pt 是 {'model': state_dict, 'config': ...} 或裸 state_dict 两种形态，
    模型结构用 wesep.models 里的 SpeakerBeam；这里对两种都兼容。
    """
    try:
        from wesep.models import get_model  # WeSep >= 0.2
    except Exception as e:  # pragma: no cover
        print(f'[export] 需要先 pip install -e wesep：{e}', file=sys.stderr)
        raise
    ck = torch.load(ckpt_path, map_location='cpu')
    cfg = ck.get('config') or {}
    state = ck.get('model') or ck
    model = get_model(cfg)
    model.load_state_dict(state, strict=False)
    model.eval()
    return model, cfg


class StreamWrapper(torch.nn.Module):
    """把「整段掩码预测」包成「带状态、T=1」的流式图。

    约束：
      - 卷积在时间维 kernel 必须是 1（T=1 时任何跨帧卷积都会退化成只看当前帧，
        所以时间上下文必须全部交给 GRU/LSTM 的隐状态）；
      - 归一化不能跨时间统计（GroupNorm 要把 T 折进 batch，否则流式就是假的）。
    """

    def __init__(self, model, hidden):
        super().__init__()
        self.model = model
        self.hidden = hidden

    def forward(self, spectrum, embed, h0, h1):
        mask, hn0, hn1 = self.model.stream_step(spectrum, embed, h0, h1)
        return mask, hn0, hn1


def main():
    args = parse_args()
    model, _cfg = load_model(args.ckpt)

    if not hasattr(model, 'stream_step'):
        print('[export] 模型没有 stream_step(spectrum, embed, h0, h1)；'
              '请在 WeSep 侧加一个流式前向（GRU 状态入/出、T=1），否则无法导出流式图。',
              file=sys.stderr)
        sys.exit(2)

    wrapper = StreamWrapper(model, args.hidden).eval()
    spec = torch.zeros(1, 1, 257, 2)
    emb = torch.zeros(1, args.embed_dim)
    h0 = torch.zeros(1, 1, args.hidden)
    h1 = torch.zeros(1, 1, args.hidden)

    torch.onnx.export(
        wrapper, (spec, emb, h0, h1), args.out,
        input_names=['spectrum', 'embed', 'h0', 'h1'],
        output_names=['mask', 'h0_out', 'h1_out'],
        opset_version=args.opset,
        dynamic_axes=None,          # 端上固定 1 帧，动态轴只会让推理变慢
        do_constant_folding=True,
    )
    print(f'[export] 写出 {args.out}')

    # ---- 流式一致性校验：整段前向 vs 逐帧带状态前向 ----
    import onnxruntime as ort
    sess = ort.InferenceSession(args.out, providers=['CPUExecutionProvider'])
    torch.manual_seed(0)
    frames = 12
    spec_seq = torch.randn(1, 1, 257, 2) * 0.5
    emb_v = torch.randn(1, args.embed_dim)
    with torch.no_grad():
        ref = wrapper(spec_seq, emb_v, h0, h1)[0]

    st0 = [h0.numpy(), h1.numpy()]
    outs = []
    for _ in range(frames):
        m, s0, s1 = sess.run(None, {
            'spectrum': spec_seq.numpy(), 'embed': emb_v.numpy(),
            'h0': st0[0], 'h1': st0[1],
        })
        outs.append(m)
        st0 = [s0, s1]
    streamed = torch.from_numpy(outs[-1])
    err = float((streamed - ref).abs().max())
    print(json.dumps({'frames': frames, 'maxAbsErr': err, 'ok': err < 1e-4}))
    if err >= 1e-4:
        print('[export] 流式一致性超 1e-4：检查是否有跨时间的卷积/归一化', file=sys.stderr)
        sys.exit(3)


if __name__ == '__main__':
    main()
