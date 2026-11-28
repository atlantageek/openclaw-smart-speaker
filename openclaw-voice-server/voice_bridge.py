#!/usr/bin/env python3
"""Local push-to-talk bridge. Audio: raw 16 kHz, mono, signed 16-bit LE PCM."""
import json
import os
import subprocess
import threading
import wave
from io import BytesIO
from flask import Flask, request, Response
from faster_whisper import WhisperModel
import numpy as np
from piper import PiperVoice

KEY = os.environ.get('VOICE_BRIDGE_KEY', '')
if not KEY:
    raise SystemExit('Set VOICE_BRIDGE_KEY before starting the bridge')
print('Loading local Whisper and Piper models...', flush=True)
whisper = WhisperModel('base.en', device='cpu', compute_type='int8', cpu_threads=4)
voice = PiperVoice.load('en_GB-alba-medium.onnx')
lock = threading.Lock()
app = Flask(__name__)

@app.post('/talk')
def talk():
    import hmac
    if not hmac.compare_digest(request.headers.get('X-Voice-Key', ''), KEY):
        return 'Unauthorized', 401
    data = request.get_data()
    if not data or len(data) > 16000 * 2 * 12 or len(data) % 2:
        return 'Expected up to 12 seconds of 16-bit PCM', 400
    if not lock.acquire(blocking=False):
        return 'Bridge busy', 503
    try:
        audio = np.frombuffer(data, dtype='<i2').astype(np.float32) / 32768.0
        segments, _ = whisper.transcribe(audio, language='en', beam_size=5)
        text = ' '.join(s.text.strip() for s in segments).strip()
        if not text:
            return 'No speech recognized', 422
        print('Heard:', text, flush=True)
        result = subprocess.run(['openclaw', 'agent', '--agent', 'main',
                                 '--session-id', 'esp32-voice', '--message', text,
                                 '--json'], capture_output=True, text=True, timeout=180)
        if result.returncode:
            print('OpenClaw error:', result.stderr, flush=True)
            return 'OpenClaw failed', 502
        try:
            payload = json.loads(result.stdout)
            replies = payload['result']['payloads']
            answer = ' '.join(p.get('text', '') for p in replies if p.get('text')).strip()
        except (ValueError, KeyError, TypeError) as exc:
            print('Unexpected OpenClaw JSON:', exc, result.stdout[:1000], flush=True)
            return 'Unexpected OpenClaw response', 502
        if not answer:
            return 'OpenClaw returned no text', 502
        print('Reply:', answer, flush=True)
        output = BytesIO()
        with wave.open(output, 'wb') as wav:
            voice.synthesize_wav(answer, wav)
        output.seek(0)
        with wave.open(output, 'rb') as wav:
            rate = wav.getframerate()
            if wav.getsampwidth() != 2 or wav.getnchannels() != 1:
                raise ValueError('Expected mono 16-bit Piper output')
            samples = np.frombuffer(wav.readframes(wav.getnframes()), dtype='<i2')
        positions = np.arange(int(len(samples) * 16000 / rate)) * rate / 16000
        pcm = np.interp(positions, np.arange(len(samples)), samples).astype('<i2')
        return Response(pcm.tobytes(), mimetype='application/octet-stream')
    except Exception as exc:
        print('Bridge error:', repr(exc), flush=True)
        return 'Bridge error; see server log', 500
    finally:
        lock.release()

if __name__ == '__main__':
    app.run(host='10.0.0.250', port=8080, threaded=True)
