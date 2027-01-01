"""Mobile Data toggle & live DNS NXDOMAIN manager card for WayClassic GUI panel."""
import socket
from PySide6.QtCore import QTimer
from PySide6.QtWidgets import (
    QFrame, QHBoxLayout, QLabel, QLineEdit, QListWidget, QListWidgetItem,
    QPushButton, QVBoxLayout, QWidget,
)


def send_net(net_sock: str, cmd: str) -> str:
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(1.0)
            s.connect(net_sock)
            s.sendall((cmd.strip() + "\n").encode("utf-8"))
            s.shutdown(socket.SHUT_WR)
            chunks = []
            while True:
                b = s.recv(4096)
                if not b:
                    break
                chunks.append(b)
            return b"".join(chunks).decode("utf-8", errors="replace")
    except OSError:
        return ""


class MobileNetCard(QFrame):
    def __init__(self, net_sock: str, modem_sock: str, on_status):
        super().__init__()
        self.net_sock, self.modem_sock, self.on_status = net_sock, modem_sock, on_status
        self.data_on = True
        self._last_sig = None
        self.setObjectName("card")
        lay = QVBoxLayout(self)
        lay.setContentsMargins(10, 9, 10, 10)
        lay.setSpacing(6)

        hdr = QLabel("МОБИЛЬНЫЙ ИНТЕРНЕТ · NXDOMAIN")
        hdr.setObjectName("sec")
        lay.addWidget(hdr)

        self.btn_data = QPushButton("📶 Мобильные данные: ВКЛ (H+)")
        self.btn_data.setObjectName("green")
        self.btn_data.clicked.connect(self._toggle_data)
        lay.addWidget(self.btn_data)

        row = QHBoxLayout()
        row.setSpacing(5)
        self.dom_edit = QLineEdit()
        self.dom_edit.setPlaceholderText("Домен для NXDOMAIN (youtube.com)")
        self.dom_edit.returnPressed.connect(self._add_domain)
        b_add = QPushButton("+ Блок")
        b_add.setObjectName("red")
        b_add.clicked.connect(self._add_domain)
        row.addWidget(self.dom_edit, 1)
        row.addWidget(b_add)
        lay.addLayout(row)

        self.block_list = QListWidget()
        self.block_list.setMaximumHeight(82)
        self.block_list.setStyleSheet(
            "QListWidget { background:#0f131a; border:1px solid #334155; border-radius:7px; padding:2px; font-size:12px; }"
            "QListWidget::item { padding:2px 4px; color:#fca5a5; }"
        )
        self.block_list.itemClicked.connect(self._remove_item)
        lay.addWidget(self.block_list)

        row2 = QHBoxLayout()
        lbl_rec = QLabel("Клик по домену ниже → NXDOMAIN:")
        lbl_rec.setStyleSheet("font-size:11px; color:#94a3b8;")
        b_clr = QPushButton("Очистить")
        b_clr.setObjectName("chip")
        b_clr.clicked.connect(self._clear_all)
        row2.addWidget(lbl_rec, 1)
        row2.addWidget(b_clr)
        lay.addLayout(row2)

        self.recent_list = QListWidget()
        self.recent_list.setMaximumHeight(92)
        self.recent_list.setStyleSheet(
            "QListWidget { background:#0f131a; border:1px solid #334155; border-radius:7px; padding:2px; font-size:11px; }"
            "QListWidget::item { padding:2px 4px; }"
        )
        self.recent_list.itemClicked.connect(self._toggle_recent)
        lay.addWidget(self.recent_list)

        self.timer = QTimer(self)
        self.timer.timeout.connect(self.refresh)
        self.timer.start(1000)
        self.refresh()

    def _toggle_data(self):
        nxt = 0 if self.data_on else 1
        send_net(self.net_sock, f"DATA {nxt}")
        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
                s.settimeout(1.0); s.connect(self.modem_sock); s.sendall(f"DATA {nxt}".encode())
        except OSError:
            pass
        self.on_status("📶 Мобильные данные включены" if nxt else "✈ Мобильные данные выключены")
        self.refresh()

    def _add_domain(self):
        dom = self.dom_edit.text().strip()
        if not dom:
            return
        rep = send_net(self.net_sock, f"BLOCK {dom}")
        if rep.startswith("OK"):
            self.dom_edit.clear()
            self.on_status(f"🚫 NXDOMAIN: {dom}")
            self.refresh()
        else:
            self.on_status("✗ Некорректный домен или нет связи")

    def _remove_item(self, item: QListWidgetItem):
        dom = item.data(256)
        if dom:
            send_net(self.net_sock, f"UNBLOCK {dom}")
            self.on_status(f"✓ Разблокирован: {dom}")
            self.refresh()

    def _clear_all(self):
        send_net(self.net_sock, "CLEAR")
        self.on_status("✓ Список NXDOMAIN очищен")
        self.refresh()

    def _toggle_recent(self, item: QListWidgetItem):
        dom, blk = item.data(256)
        cmd = f"UNBLOCK {dom}" if blk else f"BLOCK {dom}"
        send_net(self.net_sock, cmd)
        self.on_status(f"{'✓ Разблокирован' if blk else '🚫 NXDOMAIN'}: {dom}")
        self.refresh()

    def refresh(self):
        raw = send_net(self.net_sock, "STATUS")
        if not raw or raw == self._last_sig:
            return
        self._last_sig = raw
        kv = dict(line.split("=", 1) for line in raw.splitlines() if "=" in line)
        self.data_on = kv.get("DATA", "1") == "1"
        self.btn_data.setText("📶 Мобильные данные: ВКЛ (H+)" if self.data_on else "✈ Мобильные данные: ВЫКЛ")
        self.btn_data.setObjectName("green" if self.data_on else "red")
        self.btn_data.style().unpolish(self.btn_data); self.btn_data.style().polish(self.btn_data)

        self.block_list.clear()
        blocked = [d for d in kv.get("BLOCKED", "").split(",") if d]
        for d in blocked:
            it = QListWidgetItem(f"✕  {d}   (NXDOMAIN)")
            it.setData(256, d)
            self.block_list.addItem(it)

        self.recent_list.clear()
        for entry in [x for x in kv.get("RECENT", "").split(",") if ":" in x]:
            host, flag = entry.rsplit(":", 1)
            blk = flag == "1"
            it = QListWidgetItem(f"{'🚫' if blk else '🌐'}  {host}")
            it.setData(256, (host, blk))
            self.recent_list.addItem(it)
