import math
import socket
import tkinter as tk

ESP_IP = "10.253.214.168"   # <-- IP exibido no Monitor Serial do ESP32
ESP_PORT = 4210

DRY_RUN = False  # True = só imprime no terminal, não envia pro ESP32

# M1 = frente (lado esquerdo), M2 = frente (lado direito), M3 = traseira
WHEEL_ANGLES = [
    math.radians(60.0),    # M1 (GPIO 16/17) - frente
    math.radians(300.0),   # M2 (GPIO 21/22) - frente
    math.radians(180.0),   # M3 (GPIO 18/19) - traseira
]

# configuracao lado da roda
WHEEL_SIGN = [1, 1, 1]

DEADZONE = 0.08
SPEED_NORMAL = 0.55
SPEED_TURBO = 0.90
ROT_GAIN = 0.65

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)


def send(data: bytes):
    if DRY_RUN:
        print(data.decode().strip())
    else:
        sock.sendto(data, (ESP_IP, ESP_PORT))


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

    raw = [(-math.sin(a) * vx + math.cos(a) * vy + w) * s
           for a, s in zip(WHEEL_ANGLES, WHEEL_SIGN)]

    max_v = max([1.0] + [abs(x) for x in raw])
    return [round(x / max_v, 3) for x in raw]



KEYMAP = {
    "up": "frente", "w": "frente",
    "down": "tras", "s": "tras",
    "left": "esquerda", "a": "esquerda",
    "right": "direita", "d": "direita",
    "q": "giro_esq",
    "e": "giro_dir",
}


class App:
    def __init__(self, root):
        self.root = root
        self.root.title("Controle Robo Omni (UDP)")
        self.root.configure(bg="#111")
        self.turbo = False
        self.stopped = False
        self.pressed = set()   # ações atualmente seguradas

        tk.Label(root, text=f"Destino: {ESP_IP}:{ESP_PORT}", fg="#aaa", bg="#111",
                 font=("Arial", 11)).pack(pady=8)

        grid = tk.Frame(root, bg="#111")
        grid.pack(padx=16, pady=10)

        def hold_button(text, action, row, col, bg="#345"):
            b = tk.Button(grid, text=text, width=7, height=3, bg=bg, fg="#fff",
                          font=("Arial", 14, "bold"), activebackground="#4af")
            b.grid(row=row, column=col, padx=4, pady=4)
            b.bind("<ButtonPress-1>", lambda e: self.pressed.add(action))
            b.bind("<ButtonRelease-1>", lambda e: self.pressed.discard(action))
            return b

        hold_button("↺", "giro_esq", 0, 0, "#543")
        hold_button("▲", "frente",   0, 1)
        hold_button("↻", "giro_dir", 0, 2, "#543")

        hold_button("◀", "esquerda", 1, 0)
        self.btn_stop = tk.Button(grid, text="PARAR", width=7, height=3, bg="#a22",
                                  fg="#fff", font=("Arial", 12, "bold"),
                                  command=self.do_stop)
        self.btn_stop.grid(row=1, column=1, padx=4, pady=4)
        hold_button("▶", "direita", 1, 2)

        self.btn_turbo = tk.Button(grid, text="TURBO\nOFF", width=7, height=3,
                                   bg="#333", fg="#fff", font=("Arial", 11, "bold"),
                                   command=self.toggle_turbo)
        self.btn_turbo.grid(row=2, column=0, padx=4, pady=4)
        hold_button("▼", "tras", 2, 1)

        tk.Label(root, text="Teclado: setas/WASD = mover | Q/E = girar | T = turbo | Espaço = parar",
                 fg="#777", bg="#111", font=("Arial", 9)).pack(pady=(0, 8))

        root.bind("<KeyPress>", self.on_key_press)
        root.bind("<KeyRelease>", self.on_key_release)

        self._loop()

    def on_key_press(self, event):
        k = event.keysym.lower()
        if k in KEYMAP:
            self.pressed.add(KEYMAP[k])
        elif k == "space":
            self.do_stop()
        elif k == "t":
            self.toggle_turbo()

    def on_key_release(self, event):
        k = event.keysym.lower()
        if k in KEYMAP:
            self.pressed.discard(KEYMAP[k])

    # ---------- ações ----------
    def toggle_turbo(self):
        self.turbo = not self.turbo
        self.btn_turbo.config(text=f"TURBO\n{'ON' if self.turbo else 'OFF'}",
                              bg="#d80" if self.turbo else "#333")

    def do_stop(self):
        self.stopped = True
        self.pressed.clear()
        send(b"P\n")

    def get_axes(self):
        p = self.pressed
        ly = (1 if "frente" in p else 0) - (1 if "tras" in p else 0)
        lx = (1 if "direita" in p else 0) - (1 if "esquerda" in p else 0)
        rx = (1 if "giro_dir" in p else 0) - (1 if "giro_esq" in p else 0)
        return float(lx), float(ly), float(rx)

    def _loop(self):
        lx, ly, rx = self.get_axes()

        if self.stopped:
            if lx or ly or rx:
                self.stopped = False
                send(b"R\n")
        if not self.stopped:
            m1, m2, m3 = compute_motors(lx, ly, rx, self.turbo)
            send(f"M,{m1},{m2},{m3}\n".encode())

        self.root.after(60, self._loop)


if __name__ == "__main__":
    root = tk.Tk()
    App(root)
    root.mainloop()