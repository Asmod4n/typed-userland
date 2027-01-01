"""Reads the EDN that the tools write, for the tests."""
import calendar
import re
import time


class reader:
    """EDN as the tools write it. A byte string and a text are bytes here, because the old program knows no difference."""
    escapes = {"n": "\n", "t": "\t", "r": "\r", "b": "\b", "f": "\f"}
    number = re.compile(r"-?(?:Infinity|\d+(?:\.\d+)?(?:[eE][-+]?\d+)?)|NaN")
    word = re.compile(r"[A-Za-z_]+")

    def __init__(self, text):
        self.text, self.at = text, 0

    def blank(self):
        while self.at < len(self.text) and self.text[self.at] in " \n,":
            self.at += 1

    def quoted(self):
        quote, made = self.text[self.at], bytearray()
        self.at += 1
        while (one := self.text[self.at]) != quote:
            self.at += 1
            if one != "\\":
                made += one.encode()
                continue
            one = self.text[self.at]
            self.at += 1
            if one == "u" and self.text[self.at] == "{":
                end = self.text.index("}", self.at)
                made += chr(int(self.text[self.at + 1:end], 16)).encode()
                self.at = end + 1
            elif one == "u":
                made += chr(int(self.text[self.at:self.at + 4], 16)).encode()
                self.at += 4
            else:
                made += self.escapes.get(one, one).encode()
        self.at += 1
        return bytes(made)

    def item(self):
        self.blank()
        one = self.text[self.at]
        if one in "'\"":
            return self.quoted()
        if one in "[{":
            self.at += 1
            made = [] if one == "[" else {}
            while True:
                self.blank()
                if self.text[self.at] in "]}":
                    self.at += 1
                    return made
                held = self.item()
                if one == "[":
                    made.append(held)
                    continue
                self.blank()
                assert self.text[self.at] == ":"
                self.at += 1
                made[held.decode() if isinstance(held, bytes) else held] = self.item()
        if found := self.number.match(self.text, self.at):
            self.at = found.end()
            held = found.group()
            if self.text[self.at:self.at + 1] == "(":
                self.at += 1
                made = self.item()
                self.blank()
                self.at += 1
                return made[1] * 10**9 + made.get(-9, 0) if int(held) == 1001 else made
            return int(held) if held.lstrip("-").isdigit() else float(held)
        held = self.word.match(self.text, self.at).group()
        self.at += len(held)
        if self.text[self.at:self.at + 1] in ("'", '"'):
            inside = self.quoted()
            if held == "h":
                return bytes.fromhex(inside.decode())
            if held == "dt":
                return calendar.timegm(time.strptime(inside.decode(), "%Y-%m-%dT%H:%M:%SZ"))
            return inside
        return {"true": True, "false": False, "null": None, "undefined": None}[held]

    def all(self):
        made = []
        while self.blank() or self.at < len(self.text):
            held = self.item()
            if held is not None:
                made.append(held)
        return made
