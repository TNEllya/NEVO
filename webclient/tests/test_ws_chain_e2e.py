#!/usr/bin/env python3
"""V3 完整链路端到端：浏览器 WebSocket → gateway → NEVO 服务器 → gateway → WebSocket。

验证两个真实 V3 客户端（各自独立 gateway 连接）之间：
  - 屏幕共享帧：media_frame(stream=screen) → video_frame(stream=screen)
  - 共享音频帧：media_frame(stream=audio)  → audio_share_frame
  - 摄像头帧（1v1 通话）：media_frame(stream=camera) → video_frame(stream=camera)
  - 语音帧：media_frame(type=voice) → voice_frame

用法：
  python webclient/tests/test_ws_chain_e2e.py            # 本地服务器 127.0.0.1:24430
  NEVO_WS_GATEWAY=ws://127.0.0.1:8097/ws NEVO_TEST_HOST=192.168.31.39 NEVO_TEST_PORT=24430 \
      python webclient/tests/test_ws_chain_e2e.py        # 远端部署服务器
"""
import base64
import json
import os
import sys
import threading
import time
import uuid

import websocket

GATEWAY_WS = os.environ.get('NEVO_WS_GATEWAY', 'ws://127.0.0.1:8088/ws')
HOST = os.environ.get('NEVO_TEST_HOST', '127.0.0.1')
PORT = int(os.environ.get('NEVO_TEST_PORT', '24430'))
CHANNEL = int(os.environ.get('NEVO_TEST_CHANNEL', '1'))
TIMEOUT = float(os.environ.get('NEVO_TEST_TIMEOUT', '20'))


class WsClient:
    def __init__(self, name):
        self.name = name
        self.events = []
        self.lock = threading.Lock()
        self.ws = websocket.create_connection(GATEWAY_WS, timeout=10)
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()

    def _read_loop(self):
        while True:
            try:
                msg = self.ws.recv()
                if not msg:
                    continue
                data = json.loads(msg)
                with self.lock:
                    self.events.append(data)
            except Exception:
                break

    def send(self, action, params, req_id=1):
        self.ws.send(json.dumps({'action': action, 'params': params, 'id': req_id}))

    def wait_event(self, event_name, timeout=TIMEOUT):
        deadline = time.time() + timeout
        while time.time() < deadline:
            with self.lock:
                for e in self.events:
                    if e.get('event') == event_name:
                        self.events.remove(e)
                        return e
            time.sleep(0.05)
        return None

    def close(self):
        try:
            self.ws.close()
        except Exception:
            pass


def login(c, username):
    c.send('login', {'host': HOST, 'port': PORT, 'username': username, 'password': ''})
    # 等待登录完成（channel_list 事件或 state_changed）
    for _ in range(100):
        with c.lock:
            if any(e.get('event') in ('channel_list', 'state_changed') for e in c.events):
                break
        time.sleep(0.1)
    time.sleep(0.5)


def main():
    a = WsClient('wsA')
    b = WsClient('wsB')
    try:
        login(a, f'wsA_{uuid.uuid4().hex[:6]}')
        login(b, f'wsB_{uuid.uuid4().hex[:6]}')

        # 加入频道（双击语义：join_channel 命令）
        a.send('join_channel', {'channel_id': CHANNEL})
        b.send('join_channel', {'channel_id': CHANNEL})
        time.sleep(1.0)

        # A 发送：屏幕共享大帧（3000B → 服务器分片中继）+ 共享音频帧 + 摄像头帧 + 语音帧
        payloads = [
            # (media_type, stream, data_bytes, extra)
            ('video', 'screen', bytes(i % 256 for i in range(3000)),
             {'width': 1280, 'height': 720, 'fps': 15, 'keyframe': True}),
            ('video', 'audio', b'\xff\xfbOPUS-SHARE-FRAME',
             {'width': 0, 'height': 0, 'fps': 0, 'keyframe': True}),
            ('video', 'camera', b'\x00\x00\x01\x65CAMERA-NAL',
             {'width': 640, 'height': 480, 'fps': 30, 'keyframe': True}),
            ('voice', None, b'\xfa\xf1OPUS-VOICE-FRAME', {}),
        ]
        for media_type, stream, data, extra in payloads:
            params = {'type': media_type, 'data': base64.b64encode(data).decode('ascii')}
            if stream:
                params['stream'] = stream
            params.update(extra)
            a.send('media_frame', params)

        # B 端验证收到全部 4 类事件
        screen = b.wait_event('video_frame')
        audio_share = b.wait_event('audio_share_frame')
        camera = b.wait_event('video_frame')
        voice = b.wait_event('voice_frame')

        assert screen and screen['data'].get('stream') == 'screen', f'screen failed: {screen}'
        got = base64.b64decode(screen['data']['data'])
        assert len(got) == 3000, f'screen frame size {len(got)} != 3000'
        assert audio_share and audio_share['data'].get('data'), f'audio_share failed: {audio_share}'
        assert camera and camera['data'].get('stream') == 'camera', f'camera failed: {camera}'
        assert voice and voice['data'].get('data'), f'voice failed: {voice}'
        print('ALL PASS: screen(3000B) + audio_share + camera + voice 全链路同步')
    finally:
        a.close()
        b.close()


if __name__ == '__main__':
    main()
