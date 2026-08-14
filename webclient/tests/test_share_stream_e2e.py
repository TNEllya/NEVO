#!/usr/bin/env python3
"""屏幕共享/音频共享 流类型端到端测试（需本地 NEVO 服务器在 24430 运行）。

验证链路：
  发送端 MediaBridge(send_video_frame, stream_type=2/1)
    → 服务器 VideoRelay（TCP 隧道优先 / UDP 兜底）
    → 接收端 MediaBridge 解密 → WS 事件分流
      stream_type=2 → video_frame {stream:'screen'}
      stream_type=1 → audio_share_frame

两种接收模式：
  - 默认：TCP + UDP 双路（去重后单份）
  - tcp_only：接收端本地不读 UDP（模拟外网/NAT 下 UDP 回程不可达），
    仅依赖 TCP 控制连接下发（0xFE 帧）——验证视频类功能外网可用性。

另验证：>1200B 大帧多分片重组（同一 seq 多分片）。

用法：
  cd NEVO && python webclient/tests/test_share_stream_e2e.py
"""
import json
import os
import sys
import threading
import time

sys.path.insert(0, 'webclient')
sys.path.insert(0, 'src/client/gui_python')

import gateway as G
from nevo_client import NevoClient

# 目标服务器：默认本地；可用 NEVO_TEST_HOST / NEVO_TEST_PORT 覆盖（如远端部署验证）
HOST = os.environ.get('NEVO_TEST_HOST', '127.0.0.1')
PORT = int(os.environ.get('NEVO_TEST_PORT', '24430'))
CHANNEL = 1  # Root


def make_sink():
    events = []
    lock = threading.Lock()
    G.ws_send_text = lambda wfile, msg, lock_: wfile.append(json.loads(msg))
    return events, lock


def login_bridge(name, voice_sock, video_sock, events, lock, tcp_only=False):
    client = NevoClient()
    assert client.connect(HOST, PORT, name, '',
                          client_udp_port=voice_sock.getsockname()[1],
                          client_video_udp_port=video_sock.getsockname()[1]), f"{name} login failed"
    assert client.join_channel(CHANNEL), f"{name} join failed"
    bridge = G.MediaBridge(events, lock, client, voice_sock=voice_sock, video_sock=video_sock)
    # tcp_only：本地不读 UDP 视频（video_port=0 时 start 会关闭本地 video socket），
    # 但登录时仍上报视频端口建立服务端映射（TCP 下发按 session 判断，无需本地 UDP）
    bridge.start(HOST, client.server_udp_port,
                 0 if tcp_only else client.server_video_udp_port,
                 client.user_id, client.session_key)
    bridge.set_channel(CHANNEL)
    return client, bridge


def run_scenario(name_a, name_b, tcp_only_b):
    events_a, lock_a = make_sink()
    vs_a, vd_a = G.MediaBridge.pre_create_sockets()
    _, mb_a = login_bridge(name_a, vs_a, vd_a, events_a, lock_a)

    events_b, lock_b = make_sink()
    vs_b, vd_b = G.MediaBridge.pre_create_sockets()
    _, mb_b = login_bridge(name_b, vs_b, vd_b, events_b, lock_b, tcp_only=tcp_only_b)

    time.sleep(1.0)  # 等待端点注册与保活

    # A 发送：屏幕共享关键帧（stream_type=2，3000B 大帧 → 3 分片）+ 共享音频帧（stream_type=1）
    mb_a.send_video_frame(bytes(i % 256 for i in range(3000)), 1280, 720, 15, 0, True, stream_type=2)
    mb_a.send_video_frame(b'\xff\xfbOPUS-FRAME-AUDIO', 0, 0, 0, 0, True, stream_type=1)
    time.sleep(2.0)

    ev_b = [e for e in events_b if e.get('event') in ('video_frame', 'audio_share_frame')]
    ev_a = [e for e in events_a if e.get('event') in ('video_frame', 'audio_share_frame')]

    mode = 'TCP-only' if tcp_only_b else 'TCP+UDP'
    print(f"[E2E:{mode}] receiver events: {len(ev_b)}")
    for e in ev_b:
        d = e['data']
        print(f"  {e['event']}: sender={d.get('sender_id')} stream={d.get('stream', '?')} "
              f"data_len={len(d.get('data', ''))}")
    print(f"[E2E:{mode}] sender self-echo events: {len(ev_a)}")

    screen_frames = [e for e in ev_b if e['event'] == 'video_frame' and e['data'].get('stream') == 'screen']
    audio_frames = [e for e in ev_b if e['event'] == 'audio_share_frame']
    assert screen_frames, f"FAIL[{mode}]: no screen stream video_frame received"
    assert audio_frames, f"FAIL[{mode}]: no audio_share_frame received"
    assert len(ev_a) == 0, f"FAIL[{mode}]: sender received {len(ev_a)} self-echo events"
    # 大帧分片重组校验：3000B 还原
    import base64
    assert len(base64.b64decode(screen_frames[0]['data']['data'])) == 3000, \
        f"FAIL[{mode}]: fragmented NAL reassembly wrong size"
    assert audio_frames[0]['data'], "audio payload empty"
    print(f"PASS[{mode}]: stream_type=2 -> video_frame(stream=screen, 3000B reassembled); "
          f"stream_type=1 -> audio_share_frame; no self-echo")

    mb_a.stop()
    mb_b.stop()


def main():
    # 场景 1：接收端 UDP 不可达（外网/NAT 模拟）——仅 TCP 隧道
    run_scenario('sharesrc_tcp', 'sharerecv_tcp', tcp_only_b=True)
    # 场景 2：接收端双路正常（内网直连）——TCP/UDP 去重后单份
    run_scenario('sharesrc_dup', 'sharerecv_dup', tcp_only_b=False)


if __name__ == '__main__':
    main()

