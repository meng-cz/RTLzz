"""Trace the BEIR operations that contribute to a named output."""

import re


class Cones:
    def __init__(self, text):
        self.nodes = {}
        self.names = {}
        for block in re.split(r'(?=^  signal #)', text, flags=re.MULTILINE):
            match = re.match(r'  signal #(\d+) (\w+)', block)
            if not match:
                continue
            node, name = int(match[1]), match[2]
            driver = re.search(r'^    driver (\w+)(?: op="([^"]+)")?', block, re.MULTILINE)
            deps = re.findall(r'^      operand\d+ = symbol\(#(\d+)', block, re.MULTILINE)
            kind = driver[1] if driver else ''
            if driver and driver[2]:
                kind += ' ' + driver[2]
            self.nodes[node] = (kind, list(map(int, deps)))
            self.names[name] = node

    def operations(self, *names):
        pending = [self.names[name] for name in names]
        seen = set()
        kinds = []
        while pending:
            node = pending.pop()
            if node in seen:
                continue
            seen.add(node)
            kind, deps = self.nodes[node]
            kinds.append(kind)
            pending.extend(deps)
        return kinds
