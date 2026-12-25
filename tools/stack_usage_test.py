#!/usr/bin/env python3
"""Tests of stack_usage.py: python3 tools/stack_usage_test.py"""

import contextlib
import io
import itertools
import json
import os
import random
import sys
import tempfile
import unittest
from unittest import mock

import stack_usage
from stack_usage import (Firmware, Graph, base_name, gate, read_vectors, reg_count,
                         report, stack_taken)

NAMES = {
    "_ZL9mixerTaskv": "mixerTask()",
    "_ZN5Drv_a4sendEPKhj": "Drv_a::send(unsigned char const*, unsigned int)",
    "_ZN5Drv_b4sendEPKhj": "Drv_b::send(unsigned char const*, unsigned int)",
    "_ZL10mixerStack": "mixerStack",
    "_ZL3runv": "run()",
}


class Code:
    """A firmware out of a few functions, as objdump and GCC describe it"""

    def __init__(self):
        self.symbols, self.lines, self.ci = [], [], []
        self.at = {}
        self.next = 0x08000100

    def add(self, name, code, taken=None, kind="static", source="", places=()):
        start = self.next
        size = 4 * len(code)
        self.at.setdefault(name, start)
        self.symbols.append("%08x l     F .text\t%08x %s" % (start, size, name))
        self.lines.append("\n%08x <%s>:" % (start, name))
        for i, line in enumerate(code):
            self.lines.append((start + 4 * i, line))
        if taken is not None:
            title = (source + ":" if source else "") + name
            self.ci.append(
                'node: { title: "%s" label: "%s\\n%s.cpp:1:2\\n%d bytes (%s)'
                '\\n0 dynamic objects" }' % (title, name, name, taken, kind))
            self.ci += ['edge: { sourcename: "%s" targetname: '
                        '"__indirect_call" label: "%s" }' % (title, p)
                        for p in places]
        self.next = start + size
        return start

    def object(self, name, size, address=0x10000000):
        self.symbols.append(
            "%08x g     O .ccm\t%08x %s" % (address, size, name))

    def firmware(self, handlers=()):
        fw = Firmware(self.symbols, lambda l: [NAMES.get(n, n) for n in l])
        fw.read_code([
            l if isinstance(l, str) else " %x:\t%s" % (l[0], self.link(l[1]))
            for l in self.lines], handlers)
        fw.read_ci(["\n".join(self.ci)])
        return fw

    def link(self, line):
        op, _, target = line.partition(" ")
        if target.startswith("@"):
            name, _, more = target[1:].partition("+")
            target = "%x <%s>" % (self.at[name] + int(more or 0), target[1:])
        return op + "\t" + target


def config(**more):
    c = {"task_switch": 200, "tight": 100, "tasks": [
        {"name": "mixer", "stack": "mixerStack", "chain": ["mixerTask"]}]}
    c.update(more)
    return c


def mixer(code):
    code.object("_ZL10mixerStack", 1600)


def need(code, *more, taken=8, **options):
    """What the mixer needs below its 208, and if that is all"""
    c = Code()
    mixer(c)
    for name, lines, size in more:
        c.add(name, lines, size)
    c.add("_ZL9mixerTaskv", ["push {r4, lr}"] + code, taken)
    t = report(c.firmware(), config(**options))["tasks"][0]
    return t["need"] - 208, not t["at_least"]


class Names(unittest.TestCase):
    def test_base_name(self):
        for full, base in (
                ("mixerTask()", "mixerTask"),
                ("AudioQueue::wakeup()", "AudioQueue::wakeup"),
                ("Window::onEvent(unsigned short) const", "Window::onEvent"),
                ("f(int (*)(char), int) [clone .constprop.0]", "f"),
                ("f(int) [clone .isra.0] [clone .part.1]", "f"),
                ("memcpy", "memcpy"),
                ("f_read.part.0", "f_read"),
                ("uxTimerTaskStack.0", "uxTimerTaskStack"),
                ("Foo::f() const::{lambda()#1}::operator()() const",
                 "Foo::f() const::{lambda()#1}::operator()"),
                ("(anonymous namespace)::poll(int)",
                 "(anonymous namespace)::poll"),
                ("void swap<int, char>(int&, char&)", "swap<int, char>"),
                ("std::function<void (int)>::operator()(int) const",
                 "std::function<void (int)>::operator()"),
                ("run()::{lambda(int)#1}::operator()(int) const",
                 "run()::{lambda(int)#1}::operator()")):
            self.assertEqual(base_name(full), base)


class Instructions(unittest.TestCase):
    def test_registers(self):
        self.assertEqual(reg_count("{r4, lr}"), 8)
        self.assertEqual(reg_count("{r4, r5, r6, r7, r8, r9, sl, fp, lr}"), 36)
        self.assertEqual(reg_count("{r4-r11, lr}"), 36)
        self.assertEqual(reg_count("{d8-d9}"), 16)
        self.assertEqual(reg_count("{s16-s31}"), 64)
        self.assertEqual(reg_count("{r3}"), 4)

    def test_stack_taken(self):
        for op, args, size in (
                ("push", "{r4, lr}", 8), ("vpush", "{d8}", 8),
                ("stmdb", "sp!, {r4, r5, lr}", 12),
                ("vstmdb", "sp!, {d8-d9}", 16), ("sub", "sp, #16", 16),
                ("sub.w", "sp, sp, #1024", 1024),
                ("subw", "sp, sp, #1036", 1036),
                ("str.w", "lr, [sp, #-4]!", 4),
                ("strd", "r4, r5, [sp, #-16]!", 16),
                ("sub.w", "sp, sp, r3", None),
                ("str", "r0, [sp, #4]", 0), ("sub", "r3, #16", 0),
                ("stmdb", "r0!, {r4, r5}", 0), ("subs", "r3, r2, sp", 0)):
            self.assertEqual(stack_taken(op, args), size, (op, args))


class Chains(unittest.TestCase):
    def test_deepest_chain_and_context(self):
        c = Code()
        mixer(c)
        c.add("small", ["push {r4, lr}", "pop {r4, pc}"], 8)
        c.add("deep", ["sub sp, #96", "add sp, #96", "bx lr"], 96)
        c.add("mid", ["push {r4, lr}", "b.w @deep"], 8)
        c.add("_ZL9mixerTaskv",
              ["push {r4, r5, r6, lr}", "bl @small", "bl @mid"], 16,
              source="mixer_task.cpp")
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 16 + 8 + 96 + 200)
        self.assertEqual(t["spare"], 1600 - 320)
        self.assertEqual([f for f, _ in t["chain"]],
                         ["mixerTask", "mid", "deep"])
        self.assertFalse(t["at_least"])

    def test_jumps_inside_a_function_are_no_calls(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "cbz r3, @_ZL9mixerTaskv+0",
                                 "bne.n @_ZL9mixerTaskv+4",
                                 "ldr.w pc, [pc, r3, lsl #2]",
                                 "ldr.w pc, [sp], #4", "bx lr"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 208)
        self.assertFalse(t["at_least"])

    def test_library_function_is_measured_from_its_code(self):
        c = Code()
        mixer(c)
        c.add("memcpy", ["cbz r2, @memcpy+12",
                         "stmdb sp!, {r4, r5, lr}", "sub sp, #20", "bx lr"])
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @memcpy"], 8)
        r = report(c.firmware(), config())
        self.assertEqual(r["tasks"][0]["need"], 200 + 8 + 32)
        self.assertEqual(r["without_info"], 1)

    def test_saved_arguments_that_gcc_does_not_count(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r0, r1, r2, r3}", "push {r4, lr}",
                                 "sub sp, #8", "bx lr"], 16)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 32)

    def test_outer_functions_count(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bx lr"], 8)
        c.add("_task_stub", ["sub sp, #16", "blx r0"], 16)
        cfg = config()
        cfg["tasks"][0]["chain"] = ["_task_stub", "mixerTask"]
        t = report(c.firmware(), cfg)["tasks"][0]
        self.assertEqual(t["need"], 200 + 16 + 8)
        self.assertFalse(t["at_least"])

    def test_jump_to_another_function_at_the_end(self):
        for jump in ("b.n", "beq.w", "bl", "blx"):
            c = Code()
            mixer(c)
            c.add("deep", ["sub sp, #96", "bx lr"], 96)
            c.add("_ZL9mixerTaskv", ["push {r4, lr}", jump + " @deep"], 8)
            t = report(c.firmware(), config())["tasks"][0]
            self.assertEqual(t["need"], 200 + 8 + 96, jump)

    def test_code_after_functions_inside_a_function(self):
        c = Code()
        mixer(c)
        start = c.add("big", ["nop"] * 10 + ["sub sp, #96", "blx r3"])
        for i in range(1, 10):
            c.symbols.append("%08x g     F .text\t00000004 in%d" % (
                start + 4 * i, i))
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @big"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 208 + 96)
        self.assertEqual(t["unresolved"], ["big"])

    def test_last_function_without_a_size(self):
        c = Code()
        mixer(c)
        c.at["last"] = c.next + 8
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @last"], 8)
        c.add("last", ["cbz r0, @last+8", "sub sp, #96", "bx lr"])
        c.symbols[-1] = "%08x g     F .text\t00000000 last" % c.at["last"]
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 208 + 96)

    def test_function_that_goes_on_into_the_next(self):
        for end, need in (("cmp r0, #0", 100), ("bne.n @first", 100),
                          ("bx lr", 4), ("b.n @first", 4), ("udf #0", 4),
                          ("ldmia.w sp!, {r4, pc}", 4)):
            c = Code()
            mixer(c)
            c.add("first", ["push {r4}", end, "nop"])
            c.add("next", ["sub sp, #96", "bx lr"])
            c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @first"], 8)
            t = report(c.firmware(), config())["tasks"][0]
            self.assertEqual(t["need"], 208 + need, end)

    def test_jump_into_the_middle_of_a_function(self):
        self.assertEqual(need(
            ["b.w @part+4"], ("deep", ["sub sp, #400"], 400),
            ("part", ["nop", "bl @deep"], 0)), (400, True))

    def test_stub_for_a_far_function(self):
        stub = ["ldr.w pc, [pc, #0]"]
        deep = ("deep", ["sub sp, #96", "bx lr"], 96)
        self.assertEqual(need(
            ["bl @__deep_veneer"], deep, ("__deep_veneer", stub, None)),
            (96, True))
        self.assertEqual(need(
            ["bl @__gone_veneer"], deep, ("__gone_veneer", stub, None)),
            (0, False))

    def test_handler_without_a_function_symbol(self):
        c = Code()
        c.symbols += ["10008000 g       .ccm\t00000000 _main_stack_start",
                      "1000a000 g       .ccm\t00000000 _estack"]
        c.add("main", ["bx lr"], 0)
        a = c.add("A_IRQHandler", ["sub sp, #64", "bx lr"])
        c.symbols[-1] = c.symbols[-1].replace(" l     F ", " g       ")
        i = report(c.firmware([a]), config(interrupts={
            "stack": ["_main_stack_start", "_estack"], "boot": "main",
            "levels": 1, "frame": 108}), [a + 1])["interrupts"]
        self.assertEqual(i["need"], 64 + 108)

    def test_doubts_are_counted_one_by_one(self):
        a = ("a", ["blx r3"], 0)
        b = ("b", ["blx r3"], 0)
        call = ["bl @a", "bl @b"]
        self.assertFalse(need(call, a, b, edges={"a": ["b"]})[1])
        cfg = config()
        cfg["tasks"][0]["unused"] = {"a": "null"}
        self.assertFalse(need(call, a, b, tasks=cfg["tasks"])[1])
        cfg["tasks"][0]["unused"]["b"] = "null"
        self.assertTrue(need(call, a, b, tasks=cfg["tasks"])[1])
        a = ("a", ["sub.w sp, sp, r3, lsl #3", "bx lr"], None)
        b = ("b", ["sub.w sp, sp, r3", "bx lr"], None)
        self.assertFalse(need(call, a, b, largest={"a": 8})[1])
        self.assertFalse(need(call, a, b, largest={"b": 8})[1])
        self.assertEqual(need(call, a, b, largest={"a": 8, "b": 16}),
                         (16, True))

    def test_report_says_what_was_left_out(self):
        c = Code()
        mixer(c)
        c.add("a", ["bx lr"], 0)
        c.add("_ZL9mixerTaskv", ["bl @a", "bx lr"], 0)
        cfg = config()
        cfg["tasks"][0].update(never={"a": "no screen"},
                               unused={"b": "no screen", "c": "null"})
        r = report(c.firmware(), cfg)
        self.assertEqual(r["tasks"][0]["left_out"],
                         {"no screen": ["a", "b"], "null": ["c"]})
        text = io.StringIO()
        with contextlib.redirect_stdout(text):
            stack_usage.print_report(r, cfg)
        self.assertIn("left out: a, b (no screen)", text.getvalue())

    def test_two_entries_for_one_function(self):
        more = (("one", ["sub sp, #40"], 40), ("two", ["sub sp, #90"], 90),
                ("ptr", ["blx r3"], 0))
        for edges, result in (
                ({"ptr": ["two"], "pt?": ["one"]}, (90, True)),
                ({"ptr": ["one"], "pt?": ["two"]}, (90, True)),
                ({"ptr": ["gone"], "pt?": ["two"]}, (90, False)),
                ({"ptr": ["two"], "pt?": ["gone"]}, (90, False))):
            self.assertEqual(need(["bl @ptr"], *more, edges=edges),
                             result)

    def test_functions_that_overlap(self):
        # as __aeabi_dsub and __aeabi_dadd: the second starts in the first
        c = Code()
        mixer(c)
        start = c.add("dsub", ["eor r3, r3, #1", "push {r4, r5, lr}",
                               "bx lr"])
        c.symbols.append("%08x g     F .text\t%08x dadd" % (start + 4, 8))
        c.at["dadd"] = start + 4
        for name in ("dsub", "dadd"):
            d = Code()
            d.__dict__.update({k: v.copy() if hasattr(v, "copy") else v
                               for k, v in c.__dict__.items()})
            d.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @" + name], 8)
            t = report(d.firmware(), config())["tasks"][0]
            self.assertEqual(t["need"], 200 + 8 + 12, name)
            self.assertFalse(t["at_least"])

    def test_code_without_a_function_symbol(self):
        c = Code()
        mixer(c)
        c.add("asm_copy", ["push {r4, lr}", "sub sp, #512", "blx r3"])
        c.symbols[-1] = c.symbols[-1].replace(" l     F ", " g       ")
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @asm_copy"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 520)
        self.assertEqual(t["unresolved"], ["asm_copy"])

    def test_hidden_symbols_and_symbols_without_size(self):
        c = Code()
        mixer(c)
        c.add("deep", ["cbz r0, @deep+8", "sub sp, #96", "bx lr"])
        c.symbols[-1] = "%08x g     F .text\t00000000 .hidden deep" % c.at["deep"]
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @deep"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 96)
        self.assertEqual(t["chain"][-1], ["deep", 96])

    def test_largest_stack_with_the_name(self):
        for sizes in ((1600, 8), (8, 1600)):
            c = Code()
            for i, size in enumerate(sizes):
                c.object("_ZL10mixerStack", size, 0x10000000 + 0x1000 * i)
            c.add("_ZL9mixerTaskv", ["bx lr"], 0)
            t = report(c.firmware(), config())["tasks"][0]
            self.assertEqual(t["stack"], 1600)

    def test_entry_is_not_a_part_of_the_function(self):
        c = Code()
        mixer(c)
        c.add("deep", ["sub sp, #900", "bx lr"], 900)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @deep"], 8)
        c.add("_ZL9mixerTaskv.cold", ["bx lr"])
        NAMES["_ZL9mixerTaskv.cold"] = "mixerTask() [clone .cold]"
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 908)

    def test_size_of_another_function_with_the_name(self):
        # without a .ci of its own, as with -flto
        c = Code()
        mixer(c)
        c.add("_ZL3runv", ["cbz r0, @_ZL3runv+12", "push {r4, lr}",
                           "sub sp, #400", "bx lr"])
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @_ZL3runv"], 8)
        c.ci.append('node: { title: "a.cpp:_ZL3runv" label: "run\\na.cpp:1:2'
                    '\\n0 bytes (static)\\n0 dynamic objects" }')
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 408)
        c.ci.append(c.ci[-1].replace("0 bytes", "600 bytes"))
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 600)

    def test_two_static_functions_with_one_name(self):
        c = Code()
        mixer(c)
        c.add("_ZL3runv", ["sub sp, #400", "bx lr"], 400, source="a.cpp")
        second = c.next
        c.add("_ZL3runv", ["sub sp, #40", "bx lr"], 40, source="b.cpp")
        c.at["b"] = second
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @b"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 48)

    def test_far_call(self):
        c = Code()
        mixer(c)
        c.add("deep", ["sub sp, #96", "bx lr"], 96)
        c.add("__deep_veneer", ["ldr.w pc, [pc]"])
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @__deep_veneer"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 96)
        self.assertFalse(t["at_least"])

    def test_part_that_rarely_runs_is_no_recursion(self):
        c = Code()
        mixer(c)
        c.at.update({"_ZL9mixerTaskv": 0x08000110})
        c.add("f.cold", ["bl @g", "b.w @_ZL9mixerTaskv+4"])
        c.at["g"] = c.next
        c.add("g", ["sub sp, #64", "bx lr"], 64)
        self.assertEqual(c.next, c.at["_ZL9mixerTaskv"])
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "b.w @f.cold"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 64)
        self.assertFalse(t["at_least"])


class Doubts(unittest.TestCase):
    def drivers(self):
        c = Code()
        mixer(c)
        c.add("_ZN5Drv_a4sendEPKhj", ["sub sp, #24", "bx lr"], 24)
        c.add("_ZN5Drv_b4sendEPKhj", ["sub sp, #300", "bx lr"], 300)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "blx r3"], 8,
              source="mixer_task.cpp", places=["src/mixer_task.cpp:12:3"])
        return c.firmware()

    def test_pointer_that_the_config_does_not_know(self):
        t = report(self.drivers(), config())["tasks"][0]
        self.assertEqual(t["need"], 208)
        self.assertTrue(t["at_least"])
        self.assertEqual(t["unresolved"], ["mixerTask"])
        self.assertEqual(t["places"], {"mixerTask": ["src/mixer_task.cpp:12:3"]})

    def test_pointer_that_the_config_resolves(self):
        edges = {"mixerTask": ["Drv_?::send"]}
        r = report(self.drivers(), config(edges=edges))
        self.assertEqual(r["tasks"][0]["need"], 200 + 8 + 300)
        self.assertFalse(r["tasks"][0]["at_least"])
        self.assertEqual(r["not_in_firmware"], [])

    def test_switch_that_looks_like_a_pointer(self):
        jump = ["push {r4, lr}", "ldr.w pc, [r2, r3, lsl #2]"]
        call = ('edge: { sourcename: "a.cpp:_ZL9mixerTaskv" targetname: '
                '"__indirect_call" label: "a.cpp:1:2" }')
        for size, more, doubt in ((8, [], False), (None, [], True),
                                  (24, [], True),  # another function's
                                  (8, [call], True)):
            c = Code()
            mixer(c)
            c.add("_ZL9mixerTaskv", jump, size)
            c.ci += more
            t = report(c.firmware(), config())["tasks"][0]
            self.assertEqual(t["at_least"], doubt)

    def test_name_that_is_gone_leaves_the_call_unresolved(self):
        for names, need in ((["gone"], 208), (["Drv_a::send", "gone"], 232),
                            ([], 208)):
            r = report(self.drivers(), config(edges={"mixerTask": names}))
            self.assertEqual(r["tasks"][0]["need"], need)
            self.assertEqual(r["tasks"][0]["unresolved"], ["mixerTask"])
            self.assertEqual(r["not_in_firmware"], names[-1:])

    def test_every_kind_of_call_through_a_pointer(self):
        for code in ("bx r3", "blx r3", "blx lr", "ldr.w pc, [r3, #4]",
                     "mov pc, r3", "bxne r3"):
            c = Code()
            mixer(c)
            c.add("_ZL9mixerTaskv", ["push {r4, lr}", code], 8)
            t = report(c.firmware(), config())["tasks"][0]
            self.assertEqual(t["unresolved"], ["mixerTask"], code)
        for code in ("bx lr", "pop {r4, pc}", "ldr.w pc, [sp], #4",
                     "add.w sp, sp, #1000", "add sp, #8", "mov sp, r7",
                     "tbb [pc, r3]", "mov pc, lr"):
            c = Code()
            mixer(c)
            c.add("_ZL9mixerTaskv", ["push {r4, lr}", code], 8)
            t = report(c.firmware(), config())["tasks"][0]
            self.assertFalse(t["at_least"], code)

    def test_function_that_never_runs(self):
        edges = {"mixerTask": ["Drv_*::send"]}
        never = {"Drv_b::send": "not fitted"}
        c = config(edges=edges, never=never)
        self.assertEqual(report(self.drivers(), c)["tasks"][0]["need"], 232)
        c = config(edges=edges)
        c["tasks"][0]["never"] = never
        self.assertEqual(report(self.drivers(), c)["tasks"][0]["need"], 232)

    def test_recursion_counts_each_function_once(self):
        c = Code()
        mixer(c)
        c.at.update({"b": c.next + 12, "leaf": c.next + 24})
        c.add("a", ["sub sp, #40", "bl @leaf", "bl @b"], 40)
        c.add("b", ["sub sp, #60", "bl @a", "bl @b"], 60)
        c.add("leaf", ["sub sp, #100", "bx lr"], 100)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @b"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 60 + 40 + 100)
        self.assertEqual(sorted(t["recursive"]), ["a", "b"])
        self.assertTrue(t["at_least"])

    def test_function_that_calls_itself(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @_ZL9mixerTaskv"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["recursive"], ["mixerTask"])
        self.assertTrue(t["at_least"])

    def test_recursion_with_a_known_depth(self):
        c = Code()
        mixer(c)
        c.at.update({"b": c.next + 12, "leaf": c.next + 24})
        c.add("a", ["sub sp, #40", "bl @leaf", "bl @b"], 40)
        c.add("b", ["sub sp, #60", "bl @a", "bl @b"], 60)
        c.add("leaf", ["sub sp, #100", "bx lr"], 100)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @b"], 8)
        loop = [{"times": 3, "of": ["?"]}]
        t = report(c.firmware(), config(recursion=loop))["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 3 * 60 + 100)
        loop = [{"times": 9, "of": ["leaf"]}, {"times": 3, "of": ["b", "a"]}]
        t = report(c.firmware(), config(recursion=loop))["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 3 * (60 + 40) + 100)
        self.assertEqual(t["need"], 200 + sum(f[1] for f in t["chain"]))
        self.assertEqual(t["chain"][1][0], "b")
        self.assertFalse(t["at_least"])
        # one of them without a limit: not known
        loop = [{"times": 3, "of": ["b"]}]
        t = report(c.firmware(), config(recursion=loop))["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 60 + 40 + 100)
        self.assertTrue(t["at_least"])

    def test_largest_variable_size(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "sub.w sp, sp, r3"], 8,
              kind="dynamic")
        t = report(c.firmware(), config(largest={"mixerTask": 256}))
        t = t["tasks"][0]
        self.assertEqual(t["need"], 200 + 8 + 256)
        self.assertFalse(t["at_least"])

    def test_pointer_that_is_not_called(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "blx r3"], 8)
        cfg = config()
        cfg["tasks"][0]["unused"] = {"mixerTask": "always null"}
        self.assertFalse(report(c.firmware(), cfg)["tasks"][0]["at_least"])

    def test_task_without_fpu_registers(self):
        for code, need in (("vldr s0, [r3]", 208), ("blx r3", 208),
                           ("vmov.f32 s0, s1", 208), ("vadd.f32 s0, s1", 208),
                           ("nop", 80)):
            c = Code()
            mixer(c)
            c.add("deep", [code, "bx lr"], 0)
            c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @deep"], 8)
            t = report(c.firmware(), config(task_switch_no_fpu=72))
            self.assertEqual(t["tasks"][0]["need"], need, code)
        cfg = config(task_switch_no_fpu=72)
        cfg["tasks"][0]["chain"] = ["_task_stub", "mixerTask"]
        for code, need in (("vldr s0, [r3]", 208), ("nop", 80)):
            c = Code()
            mixer(c)
            c.add("_task_stub", [code, "blx r3"], 0)
            c.add("_ZL9mixerTaskv", ["push {r4, lr}"], 8)
            t = report(c.firmware(), cfg)["tasks"][0]
            self.assertEqual(t["need"], need, code)

    def test_loop_with_a_part_that_gcc_split_off(self):
        c = Code()
        mixer(c)
        c.at["f.part.0"] = c.next + 12
        c.add("f", ["sub sp, #40", "bl @f.part.0", "nop"], 40)
        c.add("f.part.0", ["sub sp, #100", "bl @f"], 100)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @f"], 8)
        for loops in ([5], [2, 5], [5, 2]):
            t = report(c.firmware(), config(recursion=[
                {"times": n, "of": ["f"]} for n in loops]))["tasks"][0]
            self.assertEqual(t["need"], 208 + 5 * 140)

    def test_loop_named_with_a_template(self):
        name = "std::_Rb_tree<int, std::pair<int const, int>, X>::_M_erase"
        NAMES["_ZTree"] = name + "(int*)"
        self.assertEqual(need(
            ["bl @_ZTree"], ("_ZTree", ["sub sp, #24", "bl @_ZTree"], 24),
            recursion=[{"times": 16,
                        "of": ["std::_Rb_tree<int, *::_M_erase"]}]),
            (16 * 24, True))
        self.assertFalse(need(
            ["bl @_ZTree"], ("_ZTree", ["sub sp, #24", "bl @_ZTree"], 24),
            recursion=[{"times": 16, "of": ["std::_Rb_tree"]}])[1])

    def test_function_that_calls_a_part_of_itself(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @_ZL9mixerTaskv+12",
                                 "pop {r4, pc}", "bx lr"], 8)
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["recursive"], [])
        self.assertEqual(t["need"], 208)

    @staticmethod
    def graph(frames, calls):
        fw = mock.Mock(frames=frames, calls=calls)
        return Graph(fw, {}, set())

    def test_deepest_against_every_chain(self):
        rnd = random.Random(1)
        for _ in range(400):
            n = rnd.randint(1, 7)
            frames = {i: rnd.randint(0, 50) for i in range(n)}
            calls = {i: set(j for j in range(n) if rnd.random() < 0.3)
                     for i in range(n)}
            best = 0
            for k in range(n):
                for rest in itertools.permutations(range(1, n), k):
                    chain = (0,) + rest
                    if all(b in calls[a] for a, b in zip(chain, chain[1:])):
                        best = max(best, sum(frames[i] for i in chain))
            depth, chain = self.graph(frames, calls).deepest(0)
            self.assertEqual(depth, best)
            self.assertEqual(sum(frames[i] for i in chain), depth)

    def test_recursion_too_large_to_try_every_chain(self):
        # 0 calls 1..n, which call each other, and n + 1, which goes deep
        n = 40
        frames = dict.fromkeys(range(n + 3), 16)
        frames[n + 2] = 4000
        calls = {i: set(range(n + 1)) for i in range(1, n + 1)}
        calls[0] = set(range(1, n + 2))
        calls[n + 1] = {0, n + 2}
        g = self.graph(frames, calls)
        self.assertGreaterEqual(g.deepest(0)[0], 4032)
        self.assertIn(0, g.cut)
        self.assertNotIn(0, self.graph({0: 1}, {0: {0}}).cut)

    def test_variable_size(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "sub.w sp, sp, r3"], 8,
              kind="dynamic")
        t = report(c.firmware(), config())["tasks"][0]
        self.assertEqual(t["variable"], ["mixerTask"])
        self.assertTrue(t["at_least"])
        for code, kind in (("sub.w sp, sp, r3", "static"),
                           ("add sp, ip", "static"), ("mov sp, r3", "static"),
                           ("nop", "dynamic")):
            c = Code()
            mixer(c)
            c.add("_ZL9mixerTaskv", ["push {r4, lr}", code], 8, kind=kind)
            t = report(c.firmware(), config())["tasks"][0]
            self.assertEqual(t["variable"], ["mixerTask"], code)


class Limits(unittest.TestCase):
    def test_gate(self):
        c = Code()
        c.object("_ZL10mixerStack", 300)
        c.add("_ZL9mixerTaskv", ["sub sp, #100", "bx lr"], 100)
        interrupts = {"tasks": config()["tasks"]}
        r = report(c.firmware(), config(**interrupts))
        r["interrupts"] = {"need": 1, "spare": 1}
        self.assertEqual(gate(r, config()), [])
        c.symbols[0] = c.symbols[0].replace("%08x _ZL" % 300, "%08x _ZL" % 299)
        r = report(c.firmware(), config(**interrupts))
        r["interrupts"] = {"need": 1, "spare": 1}
        self.assertEqual(gate(r, config()), ["mixer"])

    def test_gate_wants_a_measure(self):
        c = Code()
        c.add("_ZL9mixerTaskv", ["bx lr"], 0)
        self.assertEqual(gate(report(c.firmware(), config()), config()),
                         ["mixer", "interrupts"])

    def test_gate_for_a_task_that_has_to_be_known(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["blx r3"], 0)
        r = report(c.firmware(), config())
        r["interrupts"] = {"need": 1, "spare": 1}
        cfg = config()
        self.assertEqual(gate(r, cfg), [])
        cfg["tasks"][0]["complete"] = True
        self.assertEqual(gate(r, cfg), ["mixer"])

    def test_bytes_that_freertos_skips(self):
        c = Code()
        mixer(c)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}"], 8)
        t = report(c.firmware(), config(unusable=8))["tasks"][0]
        self.assertEqual((t["need"], t["spare"]), (216, 1384))

    def test_interrupts(self):
        c = Code()
        c.symbols += ["10008000 g       .ccm\t00000000 _main_stack_start",
                      "1000a000 g       .ccm\t00000000 _estack"]
        boot = c.add("main", ["sub sp, #500", "bx lr"], 500)
        a = c.add("A_IRQHandler", ["push {r4, lr}", "bx lr"], 8)
        b = c.add("B_IRQHandler", ["sub sp, #64", "bx lr"], 64)
        d = c.add("D_IRQHandler", ["sub sp, #32", "bx lr"], 32)
        self.assertLess(boot, a)
        i = report(c.firmware(), config(interrupts={
            "stack": ["_main_stack_start", "_estack"], "boot": "main",
            "levels": 2, "frame": 108}), [a + 1, b + 1, d + 1, b + 1, 0])
        self.assertEqual(i["interrupts"]["stack"], 0x2000)
        self.assertEqual(i["interrupts"]["need"], 500 + 64 + 32 + 2 * 108)

    def test_doubts_and_never_of_interrupts(self):
        c = Code()
        c.symbols += ["10008000 g       .ccm\t00000000 _main_stack_start",
                      "1000a000 g       .ccm\t00000000 _estack"]
        c.add("main", ["bx lr"], 0)
        a = c.add("A_IRQHandler", ["push {r4, lr}", "blx r3"], 8)
        b = c.add("B_IRQHandler", ["sub sp, #64", "bx lr"], 64)
        interrupts = {"stack": ["_main_stack_start", "_estack"],
                      "boot": "main", "levels": 2, "frame": 108}
        i = report(c.firmware(), config(interrupts=interrupts),
                   [a + 1, b + 1])["interrupts"]
        self.assertEqual(i["unresolved"], ["A_IRQHandler"])
        interrupts["never"] = {"A_IRQHandler": "not used"}
        i = report(c.firmware(), config(interrupts=interrupts),
                   [a + 1, b + 1])["interrupts"]
        self.assertEqual(i["need"], 64 + 108)
        self.assertFalse(i["at_least"])

    def test_marks(self):
        item = {"need": 1, "stack": 1000, "at_least": False, "switch": 1}
        cfg = {"tight": 5, "large": 25}
        for spare, text in ((-1, "OVER"), (0, "tight"), (49, "tight"),
                            (50, "ok"), (250, "ok"), (251, "large")):
            self.assertEqual(
                stack_usage.verdict(dict(item, spare=spare), cfg), text)
        interrupts = {"need": 1, "stack": 9, "spare": 8, "at_least": False}
        self.assertEqual(stack_usage.verdict(interrupts, cfg), "ok")
        item["at_least"] = True
        self.assertEqual(stack_usage.verdict(dict(item, spare=900), cfg),
                         "ok, needs at least this")

    def test_chain_with_a_recursion(self):
        a, b, c = ["a", 8], ["b", 16], ["c" * 90, 4]
        self.assertEqual(
            stack_usage.chain_lines([a, b, a, b, a, b, c]),
            ["      24  a  (3 times)", "      48  b  (3 times)",
             "       4  " + "c" * 50 + "..." + "c" * 26])
        self.assertEqual(len(stack_usage.chain_lines([a, a, b])), 2)
        self.assertEqual(stack_usage.chain_lines([]), [])

    def test_vectors(self):
        self.assertEqual(read_vectors([
            "firmware.elf:     file format elf32-littlearm", "",
            "Contents of section .isr_vector:",
            " 8020000 00000110 01020008 ad030008 b1030008  ................",
            " 8020010 b5030008                             ...."]),
            [0x080003ad, 0x080003b1, 0x080003b5])


class Program(unittest.TestCase):
    """main(), with the output of a toolchain"""

    def run_main(self, stack, *options, ci="radio/a.ci"):
        c = Code()
        c.object("_ZL10mixerStack", stack)
        c.symbols += ["10008000 g       .ccm\t00000000 _main_stack_start",
                      "1000a000 g       .ccm\t00000000 _estack"]
        c.add("deep", ["sub sp, #92", "bx lr"], 92)
        c.add("_ZL9mixerTaskv", ["push {r4, lr}", "bl @deep"], 8)
        c.add("main", ["bx lr"], 0)
        a = c.add("A_IRQHandler", ["bx lr"], 0)
        code = [l if isinstance(l, str) else
                " %x:\t%s" % (l[0], c.link(l[1])) for l in c.lines]
        words = [0x1000a000, 1, a + 1]
        vectors = " 8020000 " + " ".join(
            w.to_bytes(4, "little").hex() for w in words)

        def run(command, **more):
            if command[0] == "filt":
                out = [NAMES.get(n, n) for n in more["input"].splitlines()]
            else:
                out = {"-t": c.symbols, "-d": code, "-s": [vectors]}[command[1]]
            return mock.Mock(stdout="\n".join(out) + "\n")

        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, ci)
            os.makedirs(os.path.dirname(path))
            with open(path, "w") as f:
                f.write("\n".join(c.ci))
            cfg = os.path.join(folder, "config.json")
            with open(cfg, "w") as f:
                json.dump(config(skip_dirs=["bootloader"], interrupts={
                    "stack": ["_main_stack_start", "_estack"],
                    "boot": "main", "levels": 1, "frame": 108}), f)
            out = io.StringIO()
            arguments = ["stack_usage.py", "x.elf", "--ci", folder, "--config",
                         cfg, "--objdump", "dump", "--cxxfilt", "filt",
                         "--json", os.path.join(folder, "o.json"), *options]
            with mock.patch.object(sys, "argv", arguments), \
                    mock.patch.object(stack_usage.subprocess, "run", run), \
                    contextlib.redirect_stdout(out):
                try:
                    stack_usage.main()
                    code = 0
                except SystemExit as e:
                    code = e.code
            return code, out.getvalue()

    def test_exit_code(self):
        self.assertEqual(self.run_main(400, "--gate")[0], 0)
        self.assertEqual(self.run_main(300, "--gate")[0], 0)
        code, text = self.run_main(299, "--gate")
        self.assertEqual(code, 3)
        self.assertIn("not enough stack, or not measured: mixer", text)
        self.assertRegex(text, r"mixer +299 +300 +-1 +OVER")
        self.assertEqual(self.run_main(299)[0], 0)

    def test_files_of_the_compiler(self):
        self.assertIn("no .ci file", self.run_main(400, ci="a/b.su")[0])
        self.assertIn("no .ci file",
                      self.run_main(400, ci="bootloader/b.ci")[0])


if __name__ == "__main__":
    unittest.main()
