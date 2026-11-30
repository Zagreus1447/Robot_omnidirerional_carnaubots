import math
import socket
import tkinter as tk

ESP_IP = "172.23.11.168"   # <-- coloque o IP exibido no Monitor Serial do ESP32
ESP_PORT = 4210

# RPM nominal de cada motor, na MESMA ordem de WHEEL_ANGLES (M1, M2, M3)
# RPM nominal de cada motor, na MESMA ordem de WHEEL_ANGLES (M1, M2, M3)
MOTOR_RPM = [300.0, 300.0, 100.0]   # <-- ajuste conforme qual motor é o de 100 RPM

# Fator de equalização: todos passam a render como o motor mais lento
RPM_MIN = min(MOTOR_RPM)
MOTOR_SCALE = [RPM_MIN / r for r in MOTOR_RPM]   # -> [0.333, 0.333, 1.0]

WHEEL_ANGLES = [
    math.radians(60.0),
    math.radians(180.0),
    math.radians(300.0),
]

DEADZONE = 0.08
SPEED_NORMAL = 0.55
SPEED_TURBO = 0.90
ROT_GAIN = 0.65

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

def deadzone(v: float) -> float:
    if abs(v) < DEADZONE:
        return 0.0
    s = (abs(v) - DEADZONE) / (1.0 - DEADZONE)
    return s if v > 0 else -s

def compute_motors(lx: float, ly: float, rx: float, turbo: bool):
    vx = deadzone(ly)
    vy = -deadzone(lx)
    w = -deadzone(rx) * ROT_GAIN
    gain = SPEED_TURBO if turbo else SPEED_NORMAL

    vx *= gain
    vy *= gain
    w *= gain

    raw = [-math.sin(a) * vx + math.cos(a) * vy + w for a in WHEEL_ANGLES]

    # Normaliza para não passar de 1.0 (1.0 = velocidade máxima do motor de 100 RPM)
    max_v = max([1.0] + [abs(x) for x in raw])
    norm = [x / max_v for x in raw]

    # Converte a velocidade desejada para o comando de cada motor,
    # compensando o RPM diferente de cada um
    out = [n * s for n, s in zip(norm, MOTOR_SCALE)]
    return [round(x, 3) for x in out]

class VirtualStick:
    def __init__(self, parent, size=180, color="#4af"):
        self.size = size
        self.r = size // 2
        self.max_d = self.r * 0.65
        self.x = 0.0
        self.y = 0.0

        self.canvas = tk.Canvas(parent, width=size, height=size, bg="#222", highlightthickness=2, highlightbackground="#444")
        self.canvas.create_oval(8, 8, size - 8, size - 8, outline="#555", width=2)
        knob_r = 24
        self.knob = self.canvas.create_oval(
            self.r - knob_r, self.r - knob_r, self.r + knob_r, self.r + knob_r,
            fill=color, outline=""
        )
        self.knob_r = knob_r

        self.canvas.bind("<B1-Motion>", self._move)
        self.canvas.bind("<ButtonRelease-1>", self._reset)

    def _move(self, event):
        dx = (event.x - self.r) / self.max_d
        dy = (event.y - self.r) / self.max_d
        mag = math.hypot(dx, dy)
        if mag > 1.0:
            dx /= mag
            dy /= mag
        self.x = dx
        self.y = -dy
        kx = self.r + dx * self.max_d
        ky = self.r + dy * self.max_d
        self.canvas.coords(self.knob, kx - self.knob_r, ky - self.knob_r, kx + self.knob_r, ky + self.knob_r)

    def _reset(self, _event):
        self.x = 0.0
        self.y = 0.0
        self.canvas.coords(
            self.knob,
            self.r - self.knob_r, self.r - self.knob_r,
            self.r + self.knob_r, self.r + self.knob_r
        )

class App:
    def __init__(self, root):
        self.root = root
        self.root.title("Controle Robo Omni (UDP)")
        self.root.configure(bg="#111")
        self.turbo = False
        self.stopped = False

        top = tk.Frame(root, bg="#111")
        top.pack(pady=8)
        tk.Label(top, text=f"Destino: {ESP_IP}:{ESP_PORT}", fg="#aaa", bg="#111", font=("Arial", 11)).pack()

        pads = tk.Frame(root, bg="#111")
        pads.pack(padx=16, pady=10)

        self.left = VirtualStick(pads, color="#4af")
        self.left.canvas.grid(row=0, column=0, padx=12)

        btns = tk.Frame(pads, bg="#111")
        btns.grid(row=0, column=1, padx=8)

        self.btn_turbo = tk.Button(btns, text="TURBO: OFF", bg="#333", fg="#fff", width=12, height=2, command=self.toggle_turbo)
        self.btn_turbo.pack(pady=6)

        self.btn_stop = tk.Button(btns, text="PARAR", bg="#a22", fg="#fff", width=12, height=2, command=self.do_stop)
        self.btn_stop.pack(pady=6)

        self.right = VirtualStick(pads, color="#fa4")
        self.right.canvas.grid(row=0, column=2, padx=12)

        self._loop()

    def toggle_turbo(self):
        self.turbo = not self.turbo
        self.btn_turbo.config(text=f"TURBO: {'ON' if self.turbo else 'OFF'}", bg="#d80" if self.turbo else "#333")

    def do_stop(self):
        self.stopped = True
        sock.sendto(b"P\n", (ESP_IP, ESP_PORT))

    def _loop(self):
        if not self.stopped:
            m1, m2, m3 = compute_motors(self.left.x, self.left.y, self.right.x, self.turbo)
            msg = f"M,{m1},{m2},{m3}\n".encode()
            sock.sendto(msg, (ESP_IP, ESP_PORT))
        else:
            # Se o usuário mexer em algum stick, libera a parada automaticamente
            if abs(self.left.x) > 0.05 or abs(self.left.y) > 0.05 or abs(self.right.x) > 0.05:
                self.stopped = False
                sock.sendto(b"R\n", (ESP_IP, ESP_PORT))

        self.root.after(60, self._loop)

if __name__ == "__main__":
    root = tk.Tk()
    App(root)
    root.mainloop()