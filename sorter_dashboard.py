import json
import tkinter as tk
from tkinter import scrolledtext
from datetime import datetime
import paho.mqtt.client as mqtt

MQTT_BROKER = "broker.hivemq.com"
MQTT_PORT = 1883
TOPIC_STATUS = "sorter/status"
TOPIC_CMD = "sorter/cmd"


class CubeSorterApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("ESP32 Red/Yellow Cube Sorter — MQTT Control")
        self.root.geometry("680x520")
        self.root.configure(bg="#12161f")

        self.mqtt_client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        self.mqtt_client.on_connect = self.on_connect
        self.mqtt_client.on_message = self.on_message

        self.build_ui()
        self.connect_mqtt()

    def build_ui(self):
        header = tk.Label(
            self.root,
            text="CUBE SORTING SYSTEM CONTROLLER",
            font=("Segoe UI", 15, "bold"),
            fg="#4cc9f0",
            bg="#12161f",
            pady=10,
        )
        header.pack()

        self.conn_label = tk.Label(
            self.root,
            text="MQTT: Connecting...",
            font=("Segoe UI", 10),
            fg="#f9c74f",
            bg="#12161f",
        )
        self.conn_label.pack()

        telemetry_frame = tk.Frame(self.root, bg="#1b2230", padx=14, pady=12)
        telemetry_frame.pack(fill="x", padx=16, pady=10)

        self.vars = {
            "state": tk.StringVar(value="IDLE"),
            "cube": tk.StringVar(value="NONE"),
            "height": tk.StringVar(value="0.0 cm"),
            "target_box": tk.StringVar(value="-"),
            "current_box": tk.StringVar(value="1"),
            "auto": tk.StringVar(value="ON"),
        }

        cards = [
            ("System State", "state"),
            ("Detected Cube", "cube"),
            ("Measured Height", "height"),
            ("Target Box", "target_box"),
            ("Aligned Box", "current_box"),
            ("Auto Mode", "auto"),
        ]

        for idx, (title, key) in enumerate(cards):
            row, col = divmod(idx, 3)
            box = tk.Frame(telemetry_frame, bg="#252e40", padx=10, pady=8)
            box.grid(row=row, column=col, padx=6, pady=6, sticky="nsew")
            telemetry_frame.grid_columnconfigure(col, weight=1)

            tk.Label(box, text=title, font=("Segoe UI", 9), fg="#9fb3c8", bg="#252e40").pack(anchor="w")
            tk.Label(
                box,
                textvariable=self.vars[key],
                font=("Segoe UI", 12, "bold"),
                fg="#ffffff",
                bg="#252e40",
            ).pack(anchor="w", pady=(2, 0))

        ctrl_frame = tk.Frame(self.root, bg="#12161f", padx=16, pady=4)
        ctrl_frame.pack(fill="x")

        btn_style = {"font": ("Segoe UI", 10, "bold"), "bd": 0, "padx": 10, "pady": 7, "cursor": "hand2"}

        tk.Button(ctrl_frame, text="Auto ON", bg="#2ec4b6", fg="#0b132b", command=lambda: self.send_cmd("AUTO_ON"), **btn_style).grid(row=0, column=0, padx=4, pady=4, sticky="ew")
        tk.Button(ctrl_frame, text="Auto OFF", bg="#ffbf69", fg="#0b132b", command=lambda: self.send_cmd("AUTO_OFF"), **btn_style).grid(row=0, column=1, padx=4, pady=4, sticky="ew")
        tk.Button(ctrl_frame, text="Run 1 Cycle", bg="#4361ee", fg="#ffffff", command=lambda: self.send_cmd("CYCLE"), **btn_style).grid(row=0, column=2, padx=4, pady=4, sticky="ew")
        tk.Button(ctrl_frame, text="STOP ALL", bg="#ef233c", fg="#ffffff", command=lambda: self.send_cmd("STOP"), **btn_style).grid(row=0, column=3, padx=4, pady=4, sticky="ew")

        tk.Button(ctrl_frame, text="Conv 1 Fwd", bg="#2b364b", fg="#ffffff", command=lambda: self.send_cmd("CONV1_FWD"), **btn_style).grid(row=1, column=0, padx=4, pady=4, sticky="ew")
        tk.Button(ctrl_frame, text="Conv 1 Rev", bg="#2b364b", fg="#ffffff", command=lambda: self.send_cmd("CONV1_REV"), **btn_style).grid(row=1, column=1, padx=4, pady=4, sticky="ew")
        tk.Button(ctrl_frame, text="Conv 2 Step +", bg="#2b364b", fg="#ffffff", command=lambda: self.send_cmd("CONV2_FWD"), **btn_style).grid(row=1, column=2, padx=4, pady=4, sticky="ew")
        tk.Button(ctrl_frame, text="Conv 2 Step -", bg="#2b364b", fg="#ffffff", command=lambda: self.send_cmd("CONV2_REV"), **btn_style).grid(row=1, column=3, padx=4, pady=4, sticky="ew")

        for c in range(4):
            ctrl_frame.grid_columnconfigure(c, weight=1)

        log_label = tk.Label(self.root, text="Sort & MQTT Event Log", font=("Segoe UI", 10, "bold"), fg="#9fb3c8", bg="#12161f")
        log_label.pack(anchor="w", padx=18, pady=(8, 2))

        self.log_box = scrolledtext.ScrolledText(
            self.root,
            height=9,
            bg="#0d1017",
            fg="#d9e2ec",
            font=("Consolas", 9),
            state="disabled",
        )
        self.log_box.pack(fill="both", expand=True, padx=16, pady=(0, 14))

    def log(self, message: str):
        stamp = datetime.now().strftime("%H:%M:%S")
        self.log_box.configure(state="normal")
        self.log_box.insert("end", f"[{stamp}] {message}\n")
        self.log_box.see("end")
        self.log_box.configure(state="disabled")

    def connect_mqtt(self):
        try:
            self.mqtt_client.connect(MQTT_BROKER, MQTT_PORT, keepalive=60)
            self.mqtt_client.loop_start()
        except Exception as exc:
            self.conn_label.config(text=f"MQTT: Error ({exc})", fg="#ef233c")
            self.log(f"MQTT connection error: {exc}")

    def on_connect(self, client, userdata, flags, reason_code, properties=None):
        client.subscribe(TOPIC_STATUS)
        self.root.after(0, lambda: self.conn_label.config(
            text=f"MQTT: Connected ({MQTT_BROKER})", fg="#2ec4b6"
        ))
        self.root.after(0, lambda: self.log(f"Subscribed to {TOPIC_STATUS}"))

    def on_message(self, client, userdata, msg):
        raw = msg.payload.decode("utf-8", errors="ignore")
        try:
            data = json.loads(raw)
        except json.JSONDecodeError:
            self.root.after(0, lambda: self.log(f"Raw payload: {raw}"))
            return

        def update_ui():
            self.vars["state"].set(str(data.get("state", "IDLE")))
            self.vars["cube"].set(str(data.get("cube", "NONE")))
            self.vars["height"].set(f"{float(data.get('height_cm', 0.0)):.1f} cm")
            tbox = int(data.get("target_box", 0))
            self.vars["target_box"].set(f"Box {tbox}" if tbox > 0 else "-")
            self.vars["current_box"].set(f"Box {int(data.get('current_box', 1))}")
            self.vars["auto"].set("ON" if data.get("auto", False) else "OFF")
            note = data.get("note", "")
            if note:
                self.log(f"{note} | Cube={data.get('cube')} | Box={tbox if tbox > 0 else '-'}")

        self.root.after(0, update_ui)

    def send_cmd(self, cmd: str):
        self.mqtt_client.publish(TOPIC_CMD, cmd)
        self.log(f"Sent command: {cmd}")


if __name__ == "__main__":
    root = tk.Tk()
    app = CubeSorterApp(root)
    root.mainloop()
