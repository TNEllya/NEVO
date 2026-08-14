#!/usr/bin/env python3
"""屏幕共享/音频共享 流类型端到端测试（需本地 NEVO 服务器在 24430 运行）。

验证链路：
  发送端 MediaBridge(send_video_frame, stream_type=2/1)
    → 服务器 VideoRelay 原包透传（含 stream_type 字段）
    → 接收端 MediaBridge 解密 → WS 事件分流
      stream_type=2 → video_frame {stream:'screen'}
      stream_type=1 → audio_share_frame

用法：
  cd NEVO && python webclient/tests/test_share_stream_e2e.py
"""
import json
import sys
import threading
import time

sys.path.insert(0, 'webclient')
sys.path.insert(0, 'src/client/gui_python')

import gateway as G
from nevo_client import NevoClient

HOST, PORT = '127.0.0.1', 24430
CHANNEL = 1  # Root


def make_sink():
    events = []
    lock = threading.Lock()
    G.ws_send_text = lambda wfile, msg, lock_: wfile.append(json.loads(msg))
    return events, lock


def login_bridge(name, voice_sock, video_sock, events, lock):
    client = NevoClient()
    assert client.connect(HOST, PORT, name, '',
                          client_udp_port=voice_sock.getsockname()[1],
                          client_video_udp_port=video_sock.getsockname()[1]), f"{name} login failed"
    assert client.join_channel(CHANNEL), f"{name} join failed"
    bridge = G.MediaBridge(events, lock, client, voice_sock=voice_sock, video_sock=video_sock)
    bridge.start(HOST, client.server_udp_port, client.server_video_udp_port,
                 client.user_id, client.session_key)
    bridge.set_channel(CHANNEL)
    return client, bridge


def main():
    events_a, lock_a = make_sink()
    vs_a, vd_a = G.MediaBridge.pre_create_sockets()
    _, mb_a = login_bridge('sharesrc', vs_a, vd_a, events_a, lock_a)

    events_b, lock_b = make_sink()
    vs_b, vd_b = G.MediaBridge.pre_create_sockets()
    _, mb_b = login_bridge('sharerecv', vs_b, vd_b, events_b, lock_b)

    time.sleep(1.0)  # 等待端点注册与保活

    # A 发送：屏幕共享关键帧（stream_type=2）+ 应用音频共享帧（stream_type=1）
    mb_a.send_video_frame(bytes(range(64)), 1280, 720, 15, 0, True, stream_type=2)
    mb_a.send_video_frame(b'\xff\xfbOPUS-FRAME-AUDIO', 0, 0, 0, 0, True, stream_type=1)
    # 发送方自身不应收到回显（中继排除发送者端点）
    time.sleep(2.0)

    ev_b = [e for e in events_b if e.get('event') in ('video_frame', 'audio_share_frame')]
    ev_a = [e for e in events_a if e.get('event') in ('video_frame', 'audio_share_frame')]

    print(f"[E2E] receiver events: {len(ev_b)}")
    for e in ev_b:
        d = e['data']
        print(f"  {e['event']}: sender={d.get('sender_id')} stream={d.get('stream', '?')} "
              f"keyframe={d.get('keyframe', '?')} data_len={len(d.get('data', ''))}")
    print(f"[E2E] sender self-echo events: {len(ev_a)}")

    screen_frames = [e for e in ev_b if e['event'] == 'video_frame' and e['data'].get('stream') == 'screen']
    audio_frames = [e for e in ev_b if e['event'] == 'audio_share_frame']
    assert screen_frames, "FAIL: no screen stream video_frame received"
    assert audio_frames, "FAIL: no audio_share_frame received"
    assert len(ev_a) == 0, f"FAIL: sender received {len(ev_a)} self-echo events"
    assert screen_frames[0]['data']['width'] == 1280
    assert audio_frames[0]['data']['data'], "audio payload empty"
    print("ALL PASS: stream_type=2 -> video_frame(stream=screen); stream_type=1 -> audio_share_frame; no self-echo")

    mb_a.stop()
    mb_b.stop()


if __name__ == '__main__':
    main()
