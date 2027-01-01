#!/usr/bin/env python3
"""WayClassic companion GUI control panel (hardware keys, virtual SIM calls & SMS)."""
from pathlib import Path
import socket
import struct
import sys
import threading
import time
from PySide6.QtCore import Qt, QTimer
from PySide6.QtWidgets import (
    QApplication, QFrame, QGridLayout, QHBoxLayout, QLabel,
    QLineEdit, QPushButton, QVBoxLayout, QWidget,
)
from wayclassic_net_ui import MobileNetCard

STYLE = """
QWidget { background: #141820; color: #e5e7eb; font-family: 'Inter', 'Sans'; font-size: 13px; }
QFrame#card { background: #1c222d; border: 1px solid #2b3445; border-radius: 10px; }
QLabel#title { font-size: 14px; font-weight: 700; color: #f8fafc; }
QLabel#sec { font-size: 11px; font-weight: 700; color: #94a3b8; letter-spacing: 0.5px; }
QLabel#status { font-size: 12px; color: #38bdf8; padding: 4px 2px; }
QLineEdit { background: #0f131a; border: 1px solid #334155; border-radius: 7px; padding: 7px 9px; color: #f1f5f9; }
QLineEdit:focus { border: 1px solid #3b82f6; }
QPushButton { background: #263042; border: 1px solid #334155; border-radius: 8px; padding: 8px 10px; font-weight: 600; color: #f1f5f9; }
QPushButton:hover { background: #334155; }
QPushButton:pressed { background: #1e293b; }
QPushButton#green { background: #16a34a; border-color: #22c55e; }
QPushButton#green:hover { background: #15803d; }
QPushButton#red { background: #dc2626; border-color: #ef4444; }
QPushButton#red:hover { background: #b91c1c; }
QPushButton#blue { background: #2563eb; border-color: #3b82f6; }
QPushButton#blue:hover { background: #1d4ed8; }
QPushButton#chip { background: #1e293b; padding: 4px 8px; font-size: 11px; font-weight: 500; }
"""


def send_key(in_sock: str, code: int, hold: float = 0.04) -> bool:
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(2.5)
            s.connect(in_sock)
            s.sendall(struct.pack("<IiiIi", 2, 0, 0, code, 1))
            time.sleep(hold)
            s.sendall(struct.pack("<IiiIi", 2, 0, 0, code, 0))
        return True
    except OSError:
        return False


def send_modem(modem_sock: str, cmd: str) -> bool:
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(1.0)
            s.connect(modem_sock)
            s.sendall(cmd.encode("utf-8"))
        return True
    except OSError:
        return False


def make_card(title: str) -> tuple[QFrame, QVBoxLayout]:
    card = QFrame()
    card.setObjectName("card")
    lay = QVBoxLayout(card)
    lay.setContentsMargins(10, 9, 10, 10)
    lay.setSpacing(7)
    lbl = QLabel(title)
    lbl.setObjectName("sec")
    lay.addWidget(lbl)
    return card, lay


class WayClassicPanel(QWidget):
    def __init__(self, in_sock: str, modem_sock: str, title: str):
        super().__init__()
        self.in_sock, self.modem_sock = in_sock, modem_sock
        self.setWindowTitle(f"Пульт — {title}")
        self.setFixedWidth(315)
        self.setStyleSheet(STYLE)
        root = QVBoxLayout(self)
        root.setContentsMargins(12, 12, 12, 10)
        root.setSpacing(10)

        hdr = QLabel(f"WayClassic · {title}")
        hdr.setObjectName("title")
        root.addWidget(hdr)

        # Card 1: Hardware keys
        c1, l1 = make_card("КНОПКИ ТЕЛЕФОНА")
        grid = QGridLayout()
        grid.setSpacing(6)
        keys = [
            ("◀ Назад", 158, 0, 0), ("⌂ Домой", 102, 0, 1), ("☰ Меню", 139, 0, 2),
            ("🔉 Тише", 114, 1, 0), ("🔊 Громче", 115, 1, 1), ("⏻ Питание", 116, 1, 2),
        ]
        for label, code, r, c in keys:
            btn = QPushButton(label)
            btn.clicked.connect(lambda _=False, kc=code, lb=label: self._key(kc, lb))
            grid.addWidget(btn, r, c)
        l1.addLayout(grid)
        self.rec = QPushButton("⏺  Запись экрана со звуком · F9")
        self.rec.clicked.connect(self._record)
        l1.addWidget(self.rec)
        rot_row = QHBoxLayout()
        rot_row.setSpacing(5)
        for lbl, deg in (("📱 0°", "0"), ("🔄 270°", "270"), ("🔄 90°", "90")):
            rb = QPushButton(lbl)
            rb.setObjectName("chip")
            rb.clicked.connect(lambda _=False, d=deg, lb=lbl: self._rotate(d, lb))
            rot_row.addWidget(rb)
        b_pwr = QPushButton("⏻ Выкл")
        b_pwr.setObjectName("red")
        b_pwr.setStyleSheet("padding: 4px 8px; font-size: 11px;")
        b_pwr.setToolTip("Зажать кнопку питания (1.2с) — открыть меню выключения Android")
        b_pwr.clicked.connect(self._power_menu)
        rot_row.addWidget(b_pwr)
        l1.addLayout(rot_row)
        self.rec_timer = QTimer(self)
        self.rec_timer.timeout.connect(self._refresh_rec)
        self.rec_timer.start(250)
        root.addWidget(c1)

        # Card 2: Voice calls
        c2, l2 = make_card("ВИРТУАЛЬНАЯ SIM · ЗВОНОК")
        self.call_num = QLineEdit("+79990001337")
        self.call_num.setPlaceholderText("Номер телефона")
        l2.addWidget(self.call_num)
        row_call = QHBoxLayout()
        row_call.setSpacing(6)
        b_ring = QPushButton("📞 Позвонить")
        b_ring.setObjectName("green")
        b_ring.clicked.connect(self._ring)
        b_ans = QPushButton("✅ Поднять")
        b_ans.clicked.connect(lambda: self._modem("ANSWER", "✅ Трубка поднята"))
        b_end = QPushButton("📵 Сброс")
        b_end.setObjectName("red")
        b_end.clicked.connect(lambda: self._modem("HANGUP", "📵 Вызов сброшен"))
        for b in (b_ring, b_ans, b_end):
            row_call.addWidget(b)
        l2.addLayout(row_call)
        root.addWidget(c2)
        self._build_sms(root)

    def _build_sms(self, root: QVBoxLayout):
        c3, l3 = make_card("ВИРТУАЛЬНАЯ SIM · ВХОДЯЩАЯ SMS")
        self.sms_from = QLineEdit("+79990001337")
        self.sms_from.setPlaceholderText("Отправитель")
        self.sms_text = QLineEdit()
        self.sms_text.setPlaceholderText("Текст SMS (русский / English)...")
        self.sms_text.returnPressed.connect(self._send_sms)
        l3.addWidget(self.sms_from)
        l3.addWidget(self.sms_text)

        chips = QHBoxLayout()
        chips.setSpacing(5)
        for preset in ("Привет!", "Код: 4829", "Тест SIM"):
            ch = QPushButton(preset)
            ch.setObjectName("chip")
            ch.clicked.connect(lambda _=False, t=preset: self._send_preset(t))
            chips.addWidget(ch)
        l3.addLayout(chips)

        b_sms = QPushButton("✉ Отправить SMS на телефон")
        b_sms.setObjectName("blue")
        b_sms.clicked.connect(self._send_sms)
        l3.addWidget(b_sms)
        root.addWidget(c3)

        net_sock = str(Path(self.modem_sock).with_name("net.sock"))
        self.net_card = MobileNetCard(net_sock, self.modem_sock, lambda msg: self.status.setText(msg))
        root.addWidget(self.net_card)

        self.status = QLabel("● Готово · WayClassic H+")
        self.status.setObjectName("status")
        root.addWidget(self.status)

    def _record(self):
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
                sock.setblocking(False)
                sock.sendto(b"toggle", str(Path(self.in_sock).with_name("fb0.rec")))
        except OSError:
            self.status.setText("Запись недоступна")

    def _rotate(self, deg: str, label: str):
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
                sock.setblocking(False)
                sock.sendto(deg.encode("ascii"), str(Path(self.in_sock).with_name("fb0.rot")))
            self.status.setText(f"🔄 Экран: {label} (F8)")
        except OSError:
            self.status.setText("Поворот недоступен")

    def _refresh_rec(self):
        marker = Path(self.in_sock).with_name("fb0.active")
        try:
            elapsed = max(0, int(time.time() - marker.stat().st_mtime))
            self.rec.setText(f"🔴  Остановить  {elapsed//60:02}:{elapsed%60:02} · F9")
        except FileNotFoundError:
            self.rec.setText("⏺  Запись экрана со звуком · F9")

    def _key(self, code: int, label: str):
        ok = send_key(self.in_sock, code)
        self.status.setText(f"✓ Кнопка: {label}" if ok else "✗ Нет связи с input.sock")

    def _power_menu(self):
        self.status.setText("⏻ Удерживаю питание (1.2с)...")
        threading.Thread(target=send_key, args=(self.in_sock, 116, 1.2), daemon=True).start()

    def _modem(self, cmd: str, ok_msg: str):
        ok = send_modem(self.modem_sock, cmd)
        self.status.setText(ok_msg if ok else "✗ Нет связи с modem.sock")

    def _ring(self):
        num = self.call_num.text().strip() or "+79990001337"
        self._modem(f"CALL {num}", f"📞 Входящий вызов: {num}")

    def _send_preset(self, text: str):
        self.sms_text.setText(text)
        self._send_sms()

    def _send_sms(self):
        sender = self.sms_from.text().strip() or "+79990001337"
        text = self.sms_text.text().strip()
        if not text:
            self.status.setText("Введите текст SMS")
            return
        self._modem(f"SMS {sender} {text}", f"✉ SMS от {sender} доставлена")
        self.sms_text.clear()


def main():
    if len(sys.argv) < 3:
        sys.exit(2)
    app = QApplication(sys.argv[:1])
    title = sys.argv[3] if len(sys.argv) >= 4 else "Android"
    w = WayClassicPanel(sys.argv[1], sys.argv[2], title)
    w.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
