#!/usr/bin/env python3
"""
stack_usage.py - estimate the most stack that each task of the firmware needs

    python3 tools/stack_usage.py build/arm-none-eabi/firmware.elf \\
        --ci build/arm-none-eabi --config tools/stack_usage.json \\
        [--json stack_usage.json] [--gate]

With --gate the exit code is 3 when a task needs more than its stack.

The firmware has to be built with -DSTACK_USAGE=ON, which makes GCC write what
each function takes from the stack (.su) and the same with the linker names and
the calls (.ci). The calls between functions are read from the disassembly of
the linked firmware, so what the compiler inlined, cloned or shared counts as
it really is, and the libraries count too. The deepest chain of calls of a task
is the sum of what its functions take.

    need = deepest chain + what a task switch saves on the stack of the task

An interrupt only leaves its first frame on the stack of a task, which the task
switch figure includes. The handlers run on the main stack, listed apart.

What this can not see, and says so ("at least"):
  - calls through a pointer or a virtual method. The config names what they
    reach ("edges"), the others are listed with their place in the source;
  - recursion: each function is counted at most once per chain, unless the
    config says how often it can be in one ("recursion");
  - alloca and arrays of a variable size: only the fixed part is counted,
    unless the config says how large the rest can be ("largest").

The config (JSON):
  task_switch  bytes that a task switch leaves on the stack of the task
  task_switch_no_fpu  the same for a task that never uses the FPU registers
  unusable     bytes at the top of the stack of a task that FreeRTOS skips
  tight        less spare than this, in percent of the stack, gets a mark
  large        more spare than this, in percent of the stack, gets a mark
  skip_dirs    folders of --ci that are not part of this firmware
  tasks        name, stack (the symbol), chain (entry functions, outermost
               first), never (functions that do not run on this task, and why),
               unused (functions whose pointer this task does not call, and
               why), complete (true: --gate also fails when something in the
               task is not known)
  interrupts   stack ([lowest, highest] symbol), boot (function that runs on it
               before the tasks), levels (how many can interrupt each other),
               frame (bytes per level), never, unused
  edges        function with a call through a pointer: what it can call. The
               names have no arguments, * and ? are allowed for what is called.
               A name that is not in the firmware leaves the call unresolved
  recursion    list of loops of calls: "of" are the functions, one after the
               other, and "times" how often each can be in one chain. A name
               with * or ? stands for one function of several, the largest.
               All functions of the recursion have to be named
  largest      function with a variable size: the most bytes of that part
  never        functions that never run, and why
"""

import argparse
import fnmatch
import json
import os
import re
import subprocess
import sys
from bisect import bisect_right
from collections import defaultdict

REGS = {"sb": 9, "sl": 10, "fp": 11, "ip": 12, "sp": 13, "lr": 14, "pc": 15}
SEARCH_STEPS = 300000  # shared by the functions of a recursion

SYMBOL = re.compile(
    r"^([0-9a-f]{8,16}) (.{7}) (\S+)\s+([0-9a-f]{8,16})\s+(?:\.hidden )?(\S+)$")
INSTRUCTION = re.compile(r"^\s*([0-9a-f]+):\s*\t(\S+)(?:\s+(.*))?$")
BRANCH = re.compile(
    r"^(bl|blx|bx|b)(eq|ne|cs|hs|cc|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?$")
TARGET = re.compile(r"^(?:0x)?([0-9a-f]+)(?: <.*>)?$")
NODE = re.compile(r'^node: \{ title: "([^"]*)" label: "([^"]*)"')
INDIRECT = re.compile(r'^edge: \{ sourcename: "([^"]*)" '
                      r'targetname: "__indirect_call"(?: label: "([^"]*)")?')
SIZE = re.compile(r"\\n(\d+) bytes \(([^)]*)\)")


def base_name(name):
    """The name without return type, arguments and clone suffix"""
    name = re.sub(r"( \[clone [^\]]*\])+$", "", name)
    name = re.sub(r"(\.(constprop|isra|part|cold|lto_priv|\d+)(\.\d+)?)+$", "",
                  name)
    name = re.sub(r"( const| volatile| &&?)+$", "", name)
    if name.endswith(")") and not name.endswith("operator()"):
        depth = 0
        for i in range(len(name) - 1, -1, -1):
            depth += {")": 1, "(": -1}.get(name[i], 0)
            if depth == 0:
                name = name[:i]
                break
    # a template function comes with its return type: cut at the last space
    # that is not inside brackets
    depth = 0
    for i in range(len(name) - 1, -1, -1):
        depth += {">": 1, ")": 1, "}": 1, "<": -1, "(": -1, "{": -1}.get(
            name[i], 0)
        if name[i] == " " and depth == 0 and \
                not re.match(r"(const|volatile|&&?)\b.*::", name[i + 1:]) and \
                not re.search(r"\boperator\b", name[:i]):
            return name[i + 1:]
    return name


def reg_count(text):
    """Bytes of a list of registers: {r4, r5, lr}, {r4-r7}, {d8-d9}"""
    total = 0
    for item in text.strip("{} ").split(","):
        ends = [r.strip() for r in item.split("-")]
        numbers = [REGS[r] if r in REGS else int(r[1:]) for r in ends]
        size = {"d": 8, "q": 16}.get(ends[0][0], 4)
        total += (numbers[-1] - numbers[0] + 1) * size
    return total


def stack_taken(mnemonic, operands):
    """Bytes that an instruction takes from the stack, None if not fixed"""
    name = mnemonic.split(".")[0]
    regs = re.search(r"\{[^}]*\}", operands)
    if name in ("push", "vpush") or (
            name in ("stmdb", "stmfd", "vstmdb") and operands.startswith("sp!")):
        return reg_count(regs.group(0))
    if name in ("sub", "subw", "subs") and re.match(r"sp\b", operands):
        amount = re.match(r"sp, (?:\w+, )?#(0x[0-9a-f]+|\d+)$", operands)
        return int(amount.group(1), 0) if amount else None
    if name.startswith(("str", "vstr")):
        amount = re.search(r"\[sp, #-(0x[0-9a-f]+|\d+)\]!", operands)
        if amount:
            return int(amount.group(1), 0)
    return 0


class Firmware:
    def __init__(self, symbols, demangle):
        """symbols: lines of objdump -t"""
        self.names = defaultdict(list)   # address of a function: its symbols
        self.sizes = {}
        self.objects = defaultdict(list)  # name: [(address, size)]
        self.labels = {}
        for line in symbols:
            m = SYMBOL.match(line.rstrip())
            if not m or m.group(3) == "*UND*":
                continue
            address, size = int(m.group(1), 16), int(m.group(4), 16)
            name = m.group(5)
            if m.group(2)[6] == "F":
                address &= ~1
                self.names[address].append(name)
                self.sizes[address] = max(size, self.sizes.get(address, 0))
            elif not name.startswith("$"):
                self.objects[name].append((address, size))
                self.labels[address] = name
        self.measure()

        every = sorted(set(n for l in self.names.values() for n in l) |
                       set(self.objects))
        bases = dict(zip(every, map(base_name, demangle(every))))
        self.by_base = defaultdict(set)
        self.show = {}
        for address, names in self.names.items():
            for name in names:
                self.by_base[bases[name]].add(address)
            self.show[address] = bases[names[0]]
        self.object_bases = defaultdict(list)
        for name, places in self.objects.items():
            self.object_bases[bases[name]].extend(places)

        self.calls = defaultdict(set)
        self.indirect = defaultdict(int)  # calls through a pointer
        self.taken = defaultdict(int)     # what its code takes
        self.tables = defaultdict(int)    # jumps that can be a switch
        self.falls = {}     # function without a return: the one after it
        self.orphans = 0    # instructions outside of any function
        self.largest = {}   # variable size: the most, from the config
        self.float = set()  # functions that use the registers of the FPU
        self.variable = set()
        self.frames = {}
        self.no_info = set()
        self.places = defaultdict(set)

    def measure(self):
        self.starts = sorted(self.names)
        self.ends = []  # the furthest end of a function up to each start
        for start, after in zip(self.starts, self.starts[1:] + [None]):
            if not self.sizes[start]:
                self.sizes[start] = after - start if after else 0x10000
            end = start + self.sizes[start]
            self.ends.append(max(end, self.ends[-1] if self.ends else 0))

    def function_at(self, address):
        """The innermost function: assembler functions can overlap"""
        i = bisect_right(self.starts, address) - 1
        while i >= 0 and address < self.ends[i]:
            if address < self.starts[i] + self.sizes[self.starts[i]]:
                return self.starts[i]
            i -= 1
        return None

    def add_unnamed(self, addresses):
        """Code that is called but that no function symbol covers"""
        for address in [a for a in sorted(addresses)
                        if self.function_at(a) is None]:
            name = self.labels.get(address, "code_%x" % address)
            self.names[address].append(name)
            self.sizes[address] = 0
            self.show[address] = name
            self.by_base[name].add(address)
        self.measure()

    def find(self, pattern):
        """The functions with this name, * and ? allowed"""
        if "*" in pattern or "?" in pattern:
            pattern = pattern.replace("[", "[[]")
            return set(a for base, places in self.by_base.items()
                       if fnmatch.fnmatchcase(base, pattern) for a in places)
        return self.by_base.get(pattern, set())

    def read_code(self, lines, entries=()):
        """lines of objdump -d --no-show-raw-insn, addresses of handlers"""
        lines = list(lines)
        code, targets = set(), set()
        for line in lines:
            m = INSTRUCTION.match(line)
            if m:
                code.add(int(m.group(1), 16))
                target = TARGET.match(
                    re.split(r"\s*[@;]", m.group(3) or "")[0].strip())
                if target and BRANCH.match(m.group(2).split(".")[0]) and \
                        m.group(3) not in REGS:
                    targets.add(int(target.group(1), 16))
        self.add_unnamed((targets | set(entries)) & code)

        function, end, last = None, 0, (None, "", "")
        for line in lines:
            m = INSTRUCTION.match(line)
            if not m:
                continue
            address, mnemonic = int(m.group(1), 16), m.group(2)
            if mnemonic.startswith("."):
                continue
            if function is None or address in self.names or \
                    not function <= address < end:
                before, function = function, self.function_at(address)
                if function is None:
                    self.orphans += 1
                    continue
                if before is not None and before < function < end:
                    # one function goes on into another
                    self.calls[before].add(function)
                elif before is not None and function == address == end and \
                        last[0] == before and not self.leaves(*last[1:]):
                    self.falls[before] = function
                end = function + self.sizes[function]
            operands = re.split(r"\s*[@;]", m.group(3) or "")[0].strip()
            if not mnemonic.startswith("nop"):
                last = function, mnemonic.split(".")[0], operands
            branch = BRANCH.match(mnemonic.split(".")[0])
            if branch:
                self.read_branch(function, branch.group(1), operands)
                continue
            if mnemonic.startswith("add"):
                if re.match(r"sp, (sp, )?(?!r7\b|fp\b|sp\b)[a-z]", operands):
                    self.variable.add(function)
                continue
            if mnemonic.startswith(("ldr", "mov")) and \
                    re.match(r"pc, (?!\[sp\b)(?!lr)", operands):
                # a switch can look like this: the .ci file tells
                switch = re.match(r"pc, \[\w+, \w+, lsl #2\]$", operands)
                (self.tables if switch else self.indirect)[function] += 1
                continue
            if re.match(r"sp, (sp, )?(?!r7\b|fp\b|sp\b)[a-z]", operands) and \
                    mnemonic.startswith("mov"):
                self.variable.add(function)
            if mnemonic[0] == "v":
                self.float.add(function)
            taken = stack_taken(mnemonic, operands)
            if taken is None:
                self.variable.add(function)
            elif taken:
                self.taken[function] += taken
        # the linker reaches far functions through these
        for address, names in self.names.items():
            for name in names:
                m = re.match(r"__(.+)_(veneer|from_thumb|from_arm)$", name)
                targets = m and set(a for a, others in self.names.items()
                                    if m.group(1) in others)
                if targets:
                    self.indirect.pop(address, None)
                    self.calls[address] |= targets

    @staticmethod
    def leaves(name, operands):
        """The last instruction of a function: does it go somewhere else?
        A call at the end is one that does not come back"""
        return name in ("b", "bl", "blx", "bx", "udf", "tbb", "tbh") or \
            re.search(r"\bpc\b", operands) is not None

    def read_branch(self, function, kind, operands):
        target = TARGET.match(operands)
        if target and not (kind in ("bx", "blx") and operands in REGS):
            address = int(target.group(1), 16)
            target = self.function_at(address)
            # a jump inside a function is no call, a call to itself is one
            # (libgcc has parts of a function that it calls)
            inside = target == function and (
                kind not in ("bl", "blx") or address != function)
            # nor is the jump back from the part that rarely runs
            back = address != target and any(
                ".cold" in n for n in self.names[function])
            if target is not None and not inside and not back:
                self.calls[function].add(target)
        elif kind == "blx" or (kind == "bx" and operands != "lr"):
            self.indirect[function] += 1

    def read_ci(self, texts):
        """texts of the .ci files: what the compiler says that functions take"""
        known = defaultdict(set)
        places = defaultdict(set)
        for text in texts:
            for line in text.splitlines():
                m = NODE.match(line)
                if m:
                    size = SIZE.search(m.group(2))
                    if size:
                        known[m.group(1).rsplit(":", 1)[-1]].add(
                            (int(size.group(1)), size.group(2)))
                    continue
                m = INDIRECT.match(line)
                if m:
                    places[m.group(1).rsplit(":", 1)[-1]].add(m.group(2) or "?")
        for address, names in self.names.items():
            sizes = set().union(*(known.get(n, ()) for n in names))
            for name in names:
                self.places[address] |= places.get(name, set())
            if not sizes:
                self.no_info.add(address)
                if address in self.falls:
                    self.calls[address].add(self.falls[address])
                self.indirect[address] += self.tables[address]
                self.frames[address] = self.taken[address]
                continue
            # static functions of several files can share a name: the code
            # tells which one this is
            same = [s for s in sizes if s[0] == self.taken[address]]
            if self.places[address] or not same:
                self.indirect[address] += self.tables[address]
            size = max(same or sizes)[0]
            # more in the code: arguments saved by a function with "...", which
            # GCC does not count, or the size is of another function
            self.frames[address] = max(size, self.taken[address])
            if any(kind == "dynamic" for _, kind in same or sizes):
                self.variable.add(address)


class Graph:
    """The calls that one task can make"""

    def __init__(self, firmware, edges, never, loops=(), unused=()):
        self.fw = firmware
        self.edges = edges
        self.never = never
        self.loops = loops        # [(times, [functions that take turns])]
        self.unused = unused      # functions whose pointer is not called
        self.best = {}
        self.group = {}   # function: its recursion, None without one
        self.done = set()
        self.cut = set()  # recursions too large to try every order
        self.known = {}

    def callees(self, function):
        if function not in self.known:
            self.known[function] = sorted(
                c for c in self.fw.calls.get(function, set()) |
                self.edges.get(function, (set(), True))[0]
                if c not in self.never)
        return self.known[function]

    def reach(self, entries):
        seen, todo = set(), [e for e in entries if e not in self.never]
        while todo:
            function = todo.pop()
            if function not in seen:
                seen.add(function)
                todo.extend(self.callees(function))
        return seen

    def order(self, entry):
        """Groups of functions that call each other, the deepest first"""
        index, low, stack, on_stack, groups = {}, {}, [], set(), []
        index[entry] = low[entry] = 0
        stack.append(entry)
        on_stack.add(entry)
        work = [(entry, iter(self.callees(entry)))]
        while work:
            function, todo = work[-1]
            for callee in todo:
                if callee in self.done:
                    continue
                if callee not in index:
                    index[callee] = low[callee] = len(index)
                    stack.append(callee)
                    on_stack.add(callee)
                    work.append((callee, iter(self.callees(callee))))
                    break
                if callee in on_stack:
                    low[function] = min(low[function], index[callee])
            else:
                work.pop()
                if work:
                    caller = work[-1][0]
                    low[caller] = min(low[caller], low[function])
                if low[function] == index[function]:
                    group = []
                    while not group or group[-1] != function:
                        group.append(stack.pop())
                        on_stack.discard(group[-1])
                    groups.append(group)
        return groups

    def deepest(self, entry):
        """(bytes, [functions]) from entry down"""
        if entry in self.never:
            return 0, []
        if entry not in self.done:
            for group in self.order(entry):
                members = frozenset(group)
                recursive = len(group) > 1 or group[0] in self.callees(group[0])
                loop = recursive and max(
                    (self.rounds(members, *loop) for loop in self.loops
                     if members <= set().union(*loop[1])), default=None)
                for function in group:
                    self.group[function] = \
                        members if recursive and not loop else None
                if loop:
                    self.limit(members, loop[1])
                    self.done |= members
                    continue
                for function in group:
                    if recursive:
                        self.best[function] = self.search(function, members)
                    else:
                        self.best[function] = self.step(function, ())
                self.done |= members
        return self.best[entry]

    def step(self, function, skip):
        """The function and the deepest of what it calls outside of skip"""
        below = max((self.best[c] for c in self.callees(function)
                     if c not in skip), key=lambda b: b[0], default=(0, []))
        return self.fw.frames[function] + below[0], [function] + below[1]

    def rounds(self, members, times, turns):
        """(bytes, [functions]) of a recursion with a known depth"""
        chain = []
        for turn in turns:
            # the parts that GCC split off a function run on top of it
            parts = defaultdict(list)
            for function in sorted(turn & members):
                parts[self.fw.show[function]].append(function)
            chain += max(parts.values(), default=[],
                         key=lambda p: sum(self.fw.frames[f] for f in p))
        return times * sum(self.fw.frames[f] for f in chain), chain * times

    def limit(self, members, chain):
        """All rounds of a recursion, then the deepest exit"""
        total = sum(self.fw.frames[f] for f in chain)
        below = max((self.best[c] for f in members for c in self.callees(f)
                     if c not in members), key=lambda b: b[0], default=(0, []))
        for function in members:
            self.best[function] = total + below[0], chain + below[1]

    def search(self, entry, members):
        """The deepest chain in a recursion that has each function once"""
        out = {f: self.step(f, members) for f in members}
        inner = {f: [c for c in self.callees(f) if c in members]
                 for f in members}
        frames = self.fw.frames
        # the shortest way to each function and out: a minimum if there are
        # too many chains to try
        best, seen, todo = (0, []), {entry}, [(entry, 0, [])]
        for function, depth, path in todo:
            if depth + out[function][0] > best[0]:
                best = depth + out[function][0], path + out[function][1]
            for callee in inner[function]:
                if callee not in seen:
                    seen.add(callee)
                    todo.append((callee, depth + frames[function],
                                 path + [function]))
        limit = max(SEARCH_STEPS // len(members), 100)
        steps, depth, path, on_path = 0, 0, [entry], {entry}
        todo = [iter(inner[entry])]
        while path:
            callee = next((c for c in todo[-1] if c not in on_path), None)
            if callee is None:
                todo.pop()
                on_path.discard(path.pop())
                if path:
                    depth -= frames[path[-1]]
                continue
            steps += 1
            if steps > limit:
                self.cut |= members
                break
            depth += frames[path[-1]]
            path.append(callee)
            on_path.add(callee)
            todo.append(iter(inner[callee]))
            if depth + out[callee][0] > best[0]:
                best = depth + out[callee][0], path[:-1] + out[callee][1]
        return best

    def doubts(self, entries):
        """What makes the result a minimum"""
        seen = self.reach(entries)
        return {
            "unresolved": sorted(f for f in seen if self.fw.indirect.get(f)
                                 and f not in self.unused
                                 and not self.edges.get(f, ((), False))[1]),
            "recursive": sorted(f for f in seen if self.group.get(f)),
            "variable": sorted(f for f in seen & self.fw.variable
                               if f not in self.fw.largest),
        }


def expand(firmware, config, missing):
    """The functions behind the names of the config"""
    def find(name):
        found = firmware.find(name)
        if not found:
            missing.add(name)
        return found

    # function: (what it can call, whether that is all)
    edges = {}
    for caller, callees in config.get("edges", {}).items():
        found = [find(c) for c in callees]
        for function in find(caller):
            before = edges.get(function, (set(), True))
            edges[function] = (before[0].union(*found),
                               before[1] and all(found) and bool(found))
    return edges, find


def entry(graph, places):
    """The function of a task: the deepest if several have the name, as the
    parts that the compiler split off do"""
    return max(places, key=lambda p: (graph.deepest(p)[0], p), default=None)


def report(firmware, config, vectors=()):
    missing = set()
    edges, find = expand(firmware, config, missing)
    always = set().union(*(find(n) for n in config.get("never", {})), set())
    loops = [(loop["times"], [set(find(name)) for name in loop["of"]])
             for loop in config.get("recursion", [])]
    for name, most in config.get("largest", {}).items():
        for function in find(name):
            firmware.largest[function] = most
            firmware.frames[function] += most

    def graph_of(item):
        never = always.union(*(find(n) for n in item.get("never", {})))
        unused = set().union(*(find(n) for n in item.get("unused", {})))
        return Graph(firmware, edges, never, loops, unused)
    result = {"tasks": [], "interrupts": None}

    def chain_of(graph, functions):
        return [[firmware.show[f], firmware.frames[f]] for f in functions]

    def left_out(source):
        """What the config says that this task never runs, by reason"""
        reasons = defaultdict(list)
        for key in ("never", "unused"):
            for name, why in source.get(key, {}).items():
                reasons[why].append(name)
        return dict(reasons)

    def describe(graph, entries, item):
        for key, functions in graph.doubts(entries).items():
            item[key] = [firmware.show[f] for f in functions]
            if key == "unresolved":
                item["places"] = {
                    firmware.show[f]: sorted(firmware.places[f])
                    for f in functions}
        item["search_cut"] = bool(graph.cut & graph.reach(entries))
        item["at_least"] = bool(
            item["unresolved"] or item["recursive"] or item["variable"])

    for task in config["tasks"]:
        item = {"name": task["name"], "stack": None, "need": None,
                "left_out": left_out(task)}
        result["tasks"].append(item)
        sizes = firmware.object_bases.get(task["stack"], [])
        if sizes:
            item["stack"] = max(size for _, size in sizes)
        graph = graph_of(task)
        entries = [entry(graph, find(n)) for n in task["chain"]]
        if None in entries or not sizes:
            item["error"] = "entry or stack not found"
            continue
        deepest, chain = graph.deepest(entries[-1])
        outer = entries[:-1]
        item["chain"] = chain_of(graph, outer + chain)
        # the outer functions only call the next one, through a pointer
        describe(graph, entries[-1:], item)
        item["switch"] = config["task_switch"]
        if not item["at_least"] and not firmware.float & (
                graph.reach(entries[-1:]) | set(outer)):
            item["switch"] = config.get("task_switch_no_fpu", item["switch"])
        item["need"] = (sum(firmware.frames[f] for f in outer) + deepest +
                        item["switch"] + config.get("unusable", 0))
        item["spare"] = item["stack"] - item["need"]

    interrupts = config.get("interrupts")
    if interrupts:
        low, high = (firmware.object_bases.get(n, [(None, 0)])[0][0]
                     for n in interrupts["stack"])
        graph = graph_of(interrupts)
        boot = entry(graph, find(interrupts["boot"]))
        handlers = sorted(
            set(filter(None, (firmware.function_at(v & ~1)
                              for v in vectors if v & 1))) - graph.never -
            set(find("Reset_Handler")))
        rows = sorted(((graph.deepest(h), h) for h in handlers),
                      key=lambda r: -r[0][0])
        if boot is not None and low is not None and high is not None and rows:
            start = graph.deepest(boot)
            nested = rows[:interrupts["levels"]]
            item = {
                "stack": high - low, "left_out": left_out(interrupts),
                "boot": start[0], "boot_chain": chain_of(graph, start[1]),
                "need": start[0] + sum(r[0][0] + interrupts["frame"]
                                       for r in nested),
                "handlers": [{"name": firmware.show[h], "bytes": d[0],
                              "chain": chain_of(graph, d[1])}
                             for d, h in rows],
            }
            item["spare"] = item["stack"] - item["need"]
            describe(graph, [boot] + handlers, item)
            result["interrupts"] = item
    result["not_in_firmware"] = sorted(missing)
    result["functions"] = len(firmware.names)
    result["without_info"] = len(firmware.no_info)
    result["outside"] = firmware.orphans
    # for a look at what the config resolves, in case GCC inlines other calls
    result["followed"] = {
        firmware.show[f]: sorted(set(
            os.path.basename(p).split(":")[0] for p in firmware.places[f]))
        for f in sorted(edges) if firmware.indirect.get(f)}
    return result


def verdict(item, config):
    if item.get("need") is None:
        return "?? " + item.get("error", "")
    text = "OVER" if item["spare"] < 0 else \
        "tight" if 100 * item["spare"] < config.get("tight", 0) * \
        item["stack"] else "ok"
    if item["at_least"]:
        return text + ", needs at least this"
    # only for the tasks: the stack of the interrupts is also for the start-up
    if "switch" in item and \
            100 * item["spare"] > config.get("large", 100) * item["stack"]:
        return "large"
    return text


def print_report(result, config):
    rows = [(t["name"], t) for t in result["tasks"]]
    if result["interrupts"]:
        rows.append(("interrupts", result["interrupts"]))
    print("%-12s %7s %7s %7s" % ("task", "stack", "need", "spare"))
    for name, item in rows:
        values = [item.get(k) for k in ("stack", "need", "spare")]
        print("%-12s %7s %7s %7s  %s" % (
            name, *("?" if v is None else v for v in values),
            verdict(item, config)))
    print("\nbytes, with a task switch and the %d that FreeRTOS skips; %d "
          "functions, %d measured from their code; %d instructions outside of "
          "any function" % (config.get("unusable", 0), result["functions"],
                            result["without_info"], result["outside"]))
    for name, item in rows:
        if item.get("need") is None:
            continue
        print("\n== %s" % name)
        if "switch" in item:
            print("%8d  task switch" % item["switch"])
        if name == "interrupts":
            print("start-up, then one handler per level:")
            for handler in item["handlers"][:config["interrupts"]["levels"]]:
                print("  %6d  %s" % (handler["bytes"], handler["name"]))
            print("start-up:")
        for line in chain_lines(item.get("chain", item.get("boot_chain"))):
            print(line)
        for reason, functions in item.get("left_out", {}).items():
            print("left out: %s (%s)" % (", ".join(functions), reason))
        if item["recursive"]:
            print("recursion, each function counted %s once: %s" %
                  ("at most" if not item["search_cut"] else
                   "at most (and not every order was tried)",
                   shorten(item["recursive"], 12)))
        if item["variable"]:
            print("variable size, not counted: %s" %
                  shorten(item["variable"], 12))
        if item["unresolved"]:
            print("calls through a pointer, not followed (%d):" %
                  len(item["unresolved"]))
            for function in item["unresolved"][:40]:
                places = [os.path.basename(p)
                          for p in item["places"][function]]
                print("  %s  %s" % (function, shorten(places, 4)))
            if len(item["unresolved"]) > 40:
                print("  ... the others are in the JSON file")
    if result["not_in_firmware"]:
        print("\nin the config but not in this firmware (inlined or not "
              "built): %s" % ", ".join(result["not_in_firmware"]))


def short(name):
    """C++ templates can take several lines"""
    return name if len(name) < 80 else name[:50] + "..." + name[-26:]


def chain_lines(chain):
    """One line per function, and one for the rounds of a recursion"""
    lines, i = [], 0
    while i < len(chain):
        span, times = 1, 1
        for n in range(1, 5):
            k = 1
            while chain[i:i + n] == chain[i + k * n:i + (k + 1) * n]:
                k += 1
            if k > 1:
                span, times = n, k
                break
        for name, size in chain[i:i + span]:
            lines.append("  %6d  %s%s" % (
                size * times, short(name),
                "  (%d times)" % times if times > 1 else ""))
        i += span * times
    return lines


def shorten(names, count):
    names = [short(n) for n in dict.fromkeys(names)]
    more = len(names) - count
    return ", ".join(names[:count]) + (", +%d" % more if more > 0 else "")


def gate(result, config):
    """The tasks that need more than they have, or that were not measured"""
    items = [(t["name"], t) for t in result["tasks"]]
    complete = [t["name"] for t in config["tasks"] if t.get("complete")]
    items.append(("interrupts", result["interrupts"] or {}))
    return [name for name, item in items
            if item.get("need") is None or item["spare"] < 0 or
            (name in complete and item["at_least"])]


def read_vectors(lines):
    """The words of objdump -s -j .isr_vector"""
    words = []
    for line in lines:
        m = re.match(r"^ [0-9a-f]+ ((?:[0-9a-f]{8} ?){1,4})", line)
        if m:
            words += [int.from_bytes(bytes.fromhex(w), "little")
                      for w in m.group(1).split()]
    return words[2:]  # the first two are the stack and the reset


def ci_files(folders, skip):
    for folder in folders:
        for path, folders_in, files in os.walk(folder):
            folders_in[:] = sorted(d for d in folders_in if d not in skip)
            for name in sorted(files):
                if name.endswith(".ci"):
                    with open(os.path.join(path, name), errors="replace") as f:
                        yield f.read()


def main():
    parser = argparse.ArgumentParser(
        description="Most stack that each task of the firmware needs")
    parser.add_argument("elf")
    parser.add_argument("--ci", action="append", required=True,
                        help="folder with the .ci files, can be repeated")
    parser.add_argument("--config", required=True)
    parser.add_argument("--json", help="also write the result to this file")
    parser.add_argument("--gate", action="store_true",
                        help="fail when a task needs more than its stack")
    parser.add_argument("--objdump", default="arm-none-eabi-objdump")
    parser.add_argument("--cxxfilt", default="arm-none-eabi-c++filt")
    args = parser.parse_args()

    def objdump(*options):
        return subprocess.run([args.objdump, *options, args.elf], check=True,
                              stdout=subprocess.PIPE, encoding="utf-8",
                              errors="replace").stdout.splitlines()

    def demangle(names):
        return subprocess.run([args.cxxfilt], input="\n".join(names) + "\n",
                              check=True, stdout=subprocess.PIPE,
                              encoding="utf-8").stdout.splitlines()

    with open(args.config, encoding="utf-8") as f:
        config = json.load(f)
    firmware = Firmware(objdump("-t"), demangle)
    vectors = read_vectors(objdump("-s", "-j", ".isr_vector"))
    firmware.read_code(objdump("-d", "--no-show-raw-insn"),
                       [v & ~1 for v in vectors if v & 1])
    if not firmware.calls or not firmware.taken:
        sys.exit("no calls found: is this the output of objdump for ARM?")
    texts = list(ci_files(args.ci, config.get("skip_dirs", [])))
    if not texts:
        sys.exit("no .ci file: build with -DSTACK_USAGE=ON")
    firmware.read_ci(texts)
    result = report(firmware, config, vectors)
    print_report(result, config)
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(result, f, indent=1)
    over = gate(result, config)
    if args.gate and over:
        print("\nnot enough stack, or not measured: " + ", ".join(over))
        sys.exit(3)


if __name__ == "__main__":
    main()
