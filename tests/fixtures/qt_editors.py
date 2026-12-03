"""CSL desktop compatibility fixture: Qt widgets (test harness only; tests/test_browser.c desktop).

Real Qt 6 widgets in their own process, the same toolkit Telegram Desktop is
built on. Qt's own accessibility bridge (UI Automation) is what CSL sees; the
fixture never uses an automation interface itself.

    python qt_editors.py <kind> <tag> _<text, percent-encoded UTF-8> [<sel start> <sel end>]

The window title reports the editor's state exactly as tests/fixtures/editors.html does:
    CSLFX|<tag>|<kind>|rdy=1|f=<editor focused>|sub=<submits>|in=<changes>|
    fmt=<formatting signature>|s=<sel start>,<sel end>|v2=<second editor>|v=<text>
Offsets are UTF-16 units of the plain text, line breaks count as one unit and
are reported as U+23CE, spaces and NBSP as U+2423.

Kinds:
    line      QLineEdit (Enter submits)
    composer  QTextEdit as a message composer (Telegram style): Enter submits,
              Shift+Enter adds a line
    plain     QPlainTextEdit
    nested    QTextEdit with bold, italic and a link around the text
    password  QLineEdit in password mode (must be refused)
    readonly  read-only QTextEdit (must be refused)
    two       two QLineEdits (focus moves during a suggestion)
    button    a focused QPushButton (no text field)
Hooks (keys only the harness presses): F8 focus the second editor, F9 the
application prepends "Z" keeping the selection, F10 the editor is destroyed
and rebuilt with the same text.
"""
import sys
from urllib.parse import unquote

from PySide6.QtCore import QEvent, QObject, Qt, QTimer
from PySide6.QtGui import QFont, QTextCursor
from PySide6.QtWidgets import (QApplication, QLineEdit, QPlainTextEdit, QPushButton, QTextEdit, QVBoxLayout, QWidget)

KIND = sys.argv[1] if len(sys.argv) > 1 else "line"
TAG = sys.argv[2] if len(sys.argv) > 2 else "0"
RAW = sys.argv[3] if len(sys.argv) > 3 else "_"
INIT = unquote(RAW[1:] if RAW.startswith("_") else RAW)   # "_" keeps an empty text on the command line
S0 = int(sys.argv[4]) if len(sys.argv) > 4 else -1
E0 = int(sys.argv[5]) if len(sys.argv) > 5 else -1
PRE = 5 if KIND == "nested" else 0          # "Bold " precedes the text


def esc(t):
    return t.replace("\u2029", "\n").replace("\r\n", "\n").replace("\n", "\u23CE").replace(" ", "\u2423").replace("\u00A0", "\u2423")


class Fixture(QObject):
    def __init__(self):
        super().__init__()
        self.win = QWidget()
        self.win.setWindowTitle("CSLFX|loading")
        self.win.setGeometry(40, 120, 900, 420)
        self.lay = QVBoxLayout(self.win)
        f = QFont("Segoe UI", 14)
        self.win.setFont(f)
        self.submits = 0
        self.changes = 0
        self.armed = True
        self.ed = None
        self.ed2 = None
        self.last = ""
        self.build(INIT)
        if KIND == "two":
            self.ed2 = QLineEdit()
            self.ed2.setAccessibleName("Second editor")
            self.ed2.textChanged.connect(self.changed)
            self.ed2.installEventFilter(self)
            self.lay.addWidget(self.ed2)
        self.win.installEventFilter(self)
        QApplication.instance().focusChanged.connect(lambda *_: self.report())
        t = QTimer(self)
        t.timeout.connect(self.report)
        t.start(50)
        self.win.show()
        self.win.raise_()
        self.win.activateWindow()
        QTimer.singleShot(0, self.apply)

    # ---- the editor ----
    def build(self, text, html=None):
        k = KIND
        if k in ("line", "password", "two"):
            ed = QLineEdit()
            if k == "password":
                ed.setEchoMode(QLineEdit.Password)
            ed.setText(text)
            ed.returnPressed.connect(self.submit)
            ed.textChanged.connect(self.changed)
        elif k in ("composer", "nested", "readonly"):
            ed = QTextEdit()
            ed.setAcceptRichText(k == "nested")
            if html is not None:
                ed.setHtml(html)
            elif k == "nested":
                h = text.replace("&", "&amp;").replace("<", "&lt;")
                ed.setHtml('<b>Bold</b> ' + h + ' <i>italic</i> <a href="#x">link</a>')
            else:
                ed.setPlainText(text)
            ed.setReadOnly(k == "readonly")
            ed.textChanged.connect(self.changed)
        elif k == "plain":
            ed = QPlainTextEdit()
            ed.setPlainText(text)
            ed.textChanged.connect(self.changed)
        else:
            ed = QPushButton("sghl lk (a button)")
        ed.setAccessibleName("Message")
        ed.installEventFilter(self)
        self.lay.insertWidget(0, ed)
        ed.show()
        self.ed = ed

    def text(self):
        e = self.ed
        if isinstance(e, QLineEdit):
            return e.text()
        if isinstance(e, (QTextEdit, QPlainTextEdit)):
            return e.toPlainText()
        return e.text()

    def sel(self):
        e = self.ed
        if isinstance(e, QLineEdit):
            if e.hasSelectedText():
                return e.selectionStart(), e.selectionStart() + len(e.selectedText().encode("utf-16-le")) // 2
            return e.cursorPosition(), e.cursorPosition()
        if isinstance(e, (QTextEdit, QPlainTextEdit)):
            c = e.textCursor()
            return c.selectionStart(), c.selectionEnd()
        return 0, 0

    def set_sel(self, a, b):
        e = self.ed
        if isinstance(e, QLineEdit):
            e.setSelection(a, b - a) if b > a else e.setCursorPosition(a)
        elif isinstance(e, (QTextEdit, QPlainTextEdit)):
            c = e.textCursor()
            c.setPosition(a)
            c.setPosition(b, QTextCursor.KeepAnchor)
            e.setTextCursor(c)

    def fmt(self):
        if KIND != "nested":
            return "-"
        b = i = a = 0
        blk = self.ed.document().begin()
        pb = pi = pa = False
        while blk.isValid():
            it = blk.begin()
            while not it.atEnd():
                fr = it.fragment()
                if fr.isValid():
                    cf = fr.charFormat()
                    nb, ni, na = cf.fontWeight() >= QFont.Bold, cf.fontItalic(), cf.isAnchor()
                    b += nb and not pb
                    i += ni and not pi
                    a += na and not pa
                    pb, pi, pa = nb, ni, na
                it += 1
            blk = blk.next()
        return "b%di%da%d" % (b, i, a)

    # ---- events ----
    def submit(self):
        self.submits += 1
        self.report()

    def changed(self):
        self.changes += 1
        self.report()

    def apply(self):
        if not self.armed:
            return
        self.ed.setFocus(Qt.OtherFocusReason)
        if S0 >= 0:
            self.set_sel(S0 + PRE, E0 + PRE)
        self.report()

    def eventFilter(self, obj, ev):
        t = ev.type()
        if obj is self.win and t == QEvent.WindowActivate and self.armed:
            QTimer.singleShot(30, self.apply)
        if t in (QEvent.MouseButtonPress,):
            self.armed = False
        if t == QEvent.KeyPress:
            k = ev.key()
            if k in (Qt.Key_F8, Qt.Key_F9, Qt.Key_F10):
                self.hook(k)
                return True
            self.armed = False
            if KIND == "composer" and obj is self.ed and k in (Qt.Key_Return, Qt.Key_Enter) and not (ev.modifiers() & Qt.ShiftModifier):
                self.submit()
                return True
        return False

    def hook(self, k):
        if k == Qt.Key_F8:
            if self.ed2:
                self.ed2.setFocus(Qt.OtherFocusReason)
        elif k == Qt.Key_F9:
            a, b = self.sel()
            e = self.ed
            if isinstance(e, QLineEdit):
                e.setText("Z" + e.text())
            elif isinstance(e, (QTextEdit, QPlainTextEdit)):
                c = QTextCursor(e.document())
                c.insertText("Z")
            self.set_sel(a + 1, b + 1)
        elif k == Qt.Key_F10:
            text = self.text()
            old = self.ed
            self.build(text, old.toHtml() if KIND == "nested" else None)
            old.setParent(None)
            old.deleteLater()
            self.ed.setFocus(Qt.OtherFocusReason)
            n = len(self.text().encode("utf-16-le")) // 2
            self.set_sel(n, n)
        self.report()

    def report(self):
        if self.ed is None:
            return
        a, b = self.sel()
        fw = QApplication.focusWidget()
        focused = self.win.isActiveWindow() and fw is not None and (fw is self.ed or fw is self.ed2 or
                                                                    (isinstance(self.ed, (QTextEdit, QPlainTextEdit)) and fw is self.ed.viewport()))
        a = a - PRE if a >= 0 else a
        b = b - PRE if b >= 0 else b
        t = ("CSLFX|%s|%s|rdy=1|f=%d|sub=%d|in=%d|fmt=%s|s=%d,%d|v2=%s|v=%s" %
             (TAG, KIND, 1 if focused else 0, self.submits, self.changes, self.fmt(), a, b,
              esc(self.ed2.text()) if self.ed2 else "", esc(self.text())))
        if t != self.last:
            self.last = t
            self.win.setWindowTitle(t)


def main():
    app = QApplication(sys.argv[:1])
    fx = Fixture()
    rc = app.exec()
    del fx
    return rc


if __name__ == "__main__":
    sys.exit(main())
