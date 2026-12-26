"""GDB support for bco.h.

Load it with `gdb -x bco-gdb.py` or `source bco-gdb.py`, then see `help bco`.
"""

import re

import gdb
from gdb.FrameDecorator import FrameDecorator

WRAPPER_PREFIX = "bco__wrapper_"
BODY_PREFIX = "bco__body_"
NAMED_FIRST = 3
MAX_DEPTH = 64


def follow_stub(pc):
    inferior = gdb.selected_inferior()
    slot_type = gdb.lookup_type("void").pointer().pointer()
    for _ in range(4):
        if gdb.block_for_pc(pc) is not None:
            return pc
        try:
            code = bytes(inferior.read_memory(pc, 6))
        except gdb.MemoryError:
            return pc
        if code[:2] != b"\xff\x25":
            return pc
        slot = pc + 6 + int.from_bytes(code[2:], "little", signed=True)
        pc = int(gdb.Value(slot).cast(slot_type).dereference())
    return pc


def outermost_function(pc):
    block = gdb.block_for_pc(pc)
    top = None
    while block is not None:
        if block.function is not None:
            top = block
        block = block.superblock
    return top


def block_key(block):
    function = block.function
    return (block.start, block.end, function.name if function is not None else None)


def collect(top, symbols, functions):
    key = block_key(top)
    seen = set()
    for pc in range(top.start, top.end):
        block = gdb.block_for_pc(pc)
        chain = []
        while block is not None and block_key(block) != key:
            chain.append(block)
            block = block.superblock
        if block is None:
            continue
        chain.append(block)
        for member in chain:
            member_key = block_key(member)
            if member_key in seen:
                continue
            seen.add(member_key)
            if member.function is not None:
                functions.setdefault(member.function.name, member.function)
            for symbol in member:
                symbols.setdefault(symbol.name, symbol)


def find_function(scope, name):
    while scope is not None:
        for symbol in scope:
            if symbol.name == name and symbol.is_function:
                return symbol
        scope = scope.superblock
    return None


class Code:
    def __init__(self, fn):
        self.name = "??"
        self.body = None
        self.symbols = {}
        top = outermost_function(follow_stub(int(fn)))
        if top is None:
            return

        functions = {}
        collect(top, self.symbols, functions)
        self.name = top.function.name
        self.body = top.function
        if not self.name.startswith(WRAPPER_PREFIX):
            return

        self.name = self.name[len(WRAPPER_PREFIX):]
        body_name = BODY_PREFIX + self.name
        self.body = functions.get(body_name)
        if self.body is None:
            self.body = find_function(top.superblock, body_name)
            if self.body is None:
                self.body = top.function
                return
            body_top = outermost_function(int(self.body.value().address))
            if body_top is not None:
                collect(body_top, self.symbols, functions)

    def point(self, resume_point):
        index = -resume_point - NAMED_FIRST
        names = self.symbols.get("bco__yps")
        if names is not None:
            idents = [name.strip() for name in names.value().string().split(",")]
            idents = [name for name in idents if name]
            if index < len(idents):
                return idents[index]
        return "point %d" % index

    def file(self):
        return self.body.symtab.filename if self.body is not None else None

    def line_of(self, point):
        if self.body is None:
            return None
        pattern = re.compile(r"\bbco_at\s*\(\s*%s\s*\)" % re.escape(point))
        end = re.compile(r"\bbco_end\b")
        try:
            with open(self.body.symtab.fullname(), errors="replace") as source:
                for number, text in enumerate(source, 1):
                    if number < self.body.line:
                        continue
                    if pattern.search(text):
                        return number
                    if end.search(text):
                        return None
        except OSError:
            pass
        return None


def code_of(coro, cache):
    fn = int(coro["fn"])
    if fn not in cache:
        cache[fn] = Code(fn)
    return cache[fn]


def where(coro, code):
    status = str(coro["status"])
    resume_point = int(coro["resume_point"])
    if status == "BCO_TERMINATED":
        return "terminated"
    if status == "BCO_RUNNING":
        return "running"
    if resume_point == 0:
        return "not started"
    if resume_point == -1:
        return "terminating"
    if resume_point == -2:
        return "relocating"

    if resume_point > 0:
        text = "at %s:%d" % (coro["file"].string(), resume_point)
    else:
        point = code.point(resume_point)
        text = "at %s" % point
        file = code.file()
        if file is not None:
            line = code.line_of(point)
            text += ", %s:%d" % (file, line) if line is not None else ", %s" % file
    if bool(coro["relocating"]):
        text += " (reloading)"
    return text


def user_fields(struct):
    return [field for field in struct.type.fields() if not field.name.startswith("bco__")]


def args_of(coro, code):
    symbol = code.symbols.get("bco__args")
    if symbol is None:
        return "..."
    args = coro["args"].cast(symbol.type).dereference()
    return ", ".join(
        "%s=%s" % (field.name, args[field].format_string(max_depth=0))
        for field in user_fields(args)
    )


def vars_of(coro, code):
    symbol = code.symbols.get("bco__vars")
    if symbol is None:
        return []
    struct = symbol.type.target()
    stack = int(coro["stack"].address)
    align = struct.alignof
    offset = (int(coro["bp"]) - stack + align - 1) & ~(align - 1)
    values = gdb.Value(stack + offset).cast(struct.pointer()).dereference()
    return [(field.name, values[field].format_string()) for field in user_fields(values)]


def has_vars(coro):
    if str(coro["status"]) == "BCO_TERMINATED":
        return False
    return str(coro["status"]) == "BCO_RUNNING" or int(coro["resume_point"]) != 0


def print_frame(level, coro, full, cache):
    try:
        code = code_of(coro, cache)
        gdb.write("#%-2d %s (%s) %s\n" % (level, code.name, args_of(coro, code), where(coro, code)))
        if full and has_vars(coro):
            for name, value in vars_of(coro, code):
                gdb.write("        %s = %s\n" % (name, value))
    except gdb.error as error:
        gdb.write("#%-2d <%s>\n" % (level, error))


def print_chain(root, full, cache):
    chain = []
    coro = root
    while int(coro) != 0 and len(chain) < MAX_DEPTH:
        chain.append(coro.dereference())
        coro = chain[-1]["subcoro"]
    for level, frame in enumerate(reversed(chain)):
        print_frame(level, frame, full, cache)


def as_pointer(value):
    if value.type.strip_typedefs().code == gdb.TYPE_CODE_PTR:
        return value
    return value.address


def split_full(arg):
    words = arg.split(None, 1)
    if words and words[0] == "-full":
        return True, words[1] if len(words) > 1 else ""
    return False, arg.strip()


class Bco(gdb.Command):
    """Inspect bco.h coroutines.

A suspended coroutine has no native frame, so `backtrace` does not show it.
These commands read its state from the coroutine's storage instead."""

    def __init__(self):
        super().__init__("bco", gdb.COMMAND_STACK, gdb.COMPLETE_NONE, True)


class BcoBt(gdb.Command):
    """Print the bco_call chain of a coroutine, innermost first.

Usage: bco bt [-full] CORO

CORO is an expression for a bco_t pointer, the handle given to bco_spawn.
A frame shows the coroutine's name, its arguments and where it is suspended:
the file and line of a plain bco_yield, or the name of its bco_at point.
With -full, the variables declared with bco_vars are printed too."""

    def __init__(self):
        super().__init__("bco bt", gdb.COMMAND_STACK, gdb.COMPLETE_EXPRESSION)

    def invoke(self, arg, from_tty):
        full, expression = split_full(arg)
        if not expression:
            raise gdb.GdbError("Usage: bco bt [-full] CORO")
        print_chain(as_pointer(gdb.parse_and_eval(expression)), full, {})


class BcoGroup(gdb.Command):
    """Print the bco_call chain of every coroutine of a group.

Usage: bco group [-full] [GROUP]

GROUP is an expression for a bco_group_t or a pointer to one.
Without it, the expression of `set bco default-group` is used.
Each coroutine is printed as `bco bt` does."""

    def __init__(self):
        super().__init__("bco group", gdb.COMMAND_STACK, gdb.COMPLETE_EXPRESSION)

    def invoke(self, arg, from_tty):
        full, expression = split_full(arg)
        if not expression:
            expression = gdb.parameter("bco default-group")
        if not expression:
            raise gdb.GdbError("No group given and `set bco default-group` is not set")

        group = as_pointer(gdb.parse_and_eval(expression)).dereference()
        root_type = gdb.lookup_type("bco__root_t").pointer()
        cache = {}
        coro = group["first"]
        if int(coro) == 0:
            gdb.write("The group is empty.\n")
        while int(coro) != 0:
            gdb.write("coroutine %s\n" % coro.format_string())
            print_chain(coro, full, cache)
            coro = coro["root"]["stack"].address.cast(root_type)["next"]


class SetBco(gdb.Command):
    """Change a setting of the bco commands."""

    def __init__(self):
        super().__init__("set bco", gdb.COMMAND_DATA, gdb.COMPLETE_NONE, True)


class ShowBco(gdb.Command):
    """Show a setting of the bco commands."""

    def __init__(self):
        super().__init__("show bco", gdb.COMMAND_DATA, gdb.COMPLETE_NONE, True)


class DefaultGroup(gdb.Parameter):
    """The expression that `bco group` evaluates when it is given no group.

It is evaluated each time the command runs, so it can name a variable of a
module that is not loaded yet."""

    set_doc = "Set the group that `bco group` prints by default."
    show_doc = "Show the group that `bco group` prints by default."

    def __init__(self, value):
        super().__init__("bco default-group", gdb.COMMAND_DATA, gdb.PARAM_STRING)
        self.value = value

    def get_set_string(self):
        return ""

    def get_show_string(self, value):
        if not value:
            return "`bco group` has no default group."
        return "`bco group` prints %s by default." % value


class CoroFrame(FrameDecorator):
    def __init__(self, body, plumbing):
        super().__init__(body)
        self.plumbing = plumbing

    def function(self):
        return super().function()[len(BODY_PREFIX):]

    def elided(self):
        return iter(self.plumbing)


def function_name(decorator):
    name = decorator.function()
    return name if isinstance(name, str) else ""


class FrameFilter:
    def __init__(self):
        self.name = "bco"
        self.priority = 100
        self.enabled = True
        gdb.frame_filters[self.name] = self

    def filter(self, frames):
        body = None
        plumbing = []
        for frame in frames:
            name = function_name(frame)
            if body is not None:
                if name == "bco_resume" or name.startswith(WRAPPER_PREFIX):
                    plumbing.append(frame)
                    continue
                yield CoroFrame(body, plumbing)
                body = None
                plumbing = []
            if name.startswith(BODY_PREFIX):
                body = frame
            else:
                yield frame
        if body is not None:
            yield CoroFrame(body, plumbing)


def current_default_group():
    try:
        return gdb.parameter("bco default-group") or ""
    except RuntimeError:
        return ""


default_group = current_default_group()
Bco()
BcoBt()
BcoGroup()
SetBco()
ShowBco()
DefaultGroup(default_group)
FrameFilter()
