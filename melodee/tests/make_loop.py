# Loop de prueba: 2 compases a 95 BPM (bombo, caja, charles), 44,1 kHz, 16 bits estéreo.
import math, random, struct, sys, wave
sr, bpm = 44100, 95.0
n = int(sr * 8 * 60 / bpm)
L = [0.0] * n
step = 60 / bpm / 4
def add(t0, f):
    i0 = int(t0 * sr)
    for i in range(int(.25 * sr)):
        if i0 + i < n: L[i0 + i] += f(i / sr)
random.seed(1)
for s in range(32):
    t = s * step
    if s % 8 in (0, 3) or s == 22: add(t, lambda x: math.sin(2*math.pi*(50+90*math.exp(-x*30))*x) * math.exp(-x*9) * .9)
    if s % 8 == 4: add(t, lambda x: (random.uniform(-1,1)*.6 + math.sin(2*math.pi*190*x)*.4) * math.exp(-x*18) * .7)
    if s % 2 == 0: add(t, lambda x: random.uniform(-1,1) * math.exp(-x*70) * .25)
w = wave.open(sys.argv[1], 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
w.writeframes(b''.join(struct.pack('<hh', int(max(-1,min(1,v))*30000), int(max(-1,min(1,v*.9))*30000)) for v in L)); w.close()
