"""GDB and LLDB support for bco.h.

GDB: load it with `gdb -x bco-debug.py` or `source bco-debug.py`.
LLDB: load it with `script exec(open("bco-debug.py").read())`, since
`command script import` refuses a file whose name has a dash.
Then see `help bco`.
"""

import re

# gdb is tried first: lldb's module can be imported from inside gdb when it is
# installed system-wide, and gdb's can never be imported from inside lldb.
try:
    import gdb
except ImportError:
    gdb = None
    import lldb

WRAPPER_PREFIX = "bco__wrapper_"
BODY_PREFIX = "bco__body_"
NAMED_FIRST = 3
MAX_DEPTH = 64
END = re.compile(r"\bbco_end\b")
YIELD_POINTS = re.compile(r"\bbco_yield_points\s*\(([^)]*)\)")
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)

BCO_HELP = """Inspect bco.h coroutines.

A suspended coroutine has no native frame, so `backtrace` does not show it.
These commands read its state from the coroutine's storage instead."""

BT_HELP = """Print the bco_call chain of a coroutine, innermost first.

Usage: bco bt [-full] CORO

CORO is an expression for a bco_t pointer, the handle given to bco_spawn.
A frame shows the coroutine's name, its arguments and where it is suspended:
the file and line of a plain bco_yield, or the name of its bco_at point.
With -full, the variables declared with bco_vars are printed too."""

GROUP_HELP = """Print the bco_call chain of every coroutine of a group.

Usage: bco group [-full] [GROUP]

GROUP is an expression for a bco_group_t or a pointer to one.
Without it, the expression given to `bco default-group` is used.
Each coroutine is printed as `bco bt` does."""

DEFAULT_GROUP_HELP = """Set or show the group that `bco group` prints when it is given none.

Usage: bco default-group [GROUP]

GROUP is an expression, as `bco group` takes. It is evaluated each time that
command runs, so it can name a variable of a module that is not loaded yet.
Without GROUP, the current one is shown."""

default_group = globals().get("default_group", "")


def follow_stub(dbg, pc):
    for _ in range(4):
        if dbg.function_at(pc) is not None:
            return pc
        code = dbg.read(pc, 6)
        if code is None or code[:2] != b"\xff\x25":
            return pc
        slot = dbg.read(pc + 6 + int.from_bytes(code[2:], "little", signed=True), 8)
        if slot is None:
            return pc
        pc = int.from_bytes(slot, "little")
    return pc


class Code:
    def __init__(self, dbg, fn):
        self.dbg = dbg
        self.name = "??"
        self.symbols = {}
        top = dbg.function_at(follow_stub(dbg, fn))
        if top is None:
            return

        inlined = set()
        dbg.collect(top, self.symbols, inlined)
        self.name = dbg.function_name(top)
        if not self.name.startswith(WRAPPER_PREFIX):
            return

        self.name = self.name[len(WRAPPER_PREFIX):]
        body_name = BODY_PREFIX + self.name
        if body_name not in inlined:
            body = dbg.find_function(top, body_name)
            if body is not None:
                dbg.collect(body, self.symbols, inlined)

    def source(self):
        args = self.symbols.get("bco__args")
        if args is None:
            return None, 0, []
        shown, path, first = self.dbg.decl(args)
        lines = []
        try:
            with open(path, errors="replace") as source:
                for number, text in enumerate(source, 1):
                    if number < first:
                        continue
                    lines.append(text)
                    if END.search(text):
                        break
        except OSError:
            pass
        return shown, first, lines

    def declared_points(self):
        names = self.symbols.get("bco__yps")
        if names is not None:
            return self.dbg.symbol_string(names)
        # lldb does not list a static of a function that was inlined, so there the
        # names are read from the source, as the line of a point already is.
        text = COMMENT.sub("", "".join(self.source()[2]))
        match = YIELD_POINTS.search(text)
        return match.group(1) if match is not None else ""

    def point(self, resume_point):
        index = -resume_point - NAMED_FIRST
        idents = [name.strip() for name in self.declared_points().split(",")]
        idents = [name for name in idents if name]
        if index < len(idents):
            return idents[index]
        return "point %d" % index

    def location_of(self, point):
        shown, first, lines = self.source()
        pattern = re.compile(r"\bbco_at\s*\(\s*%s\s*\)" % re.escape(point))
        for number, text in enumerate(lines, first):
            if pattern.search(text):
                return "%s:%d" % (shown, number)
        return shown


def code_of(dbg, coro, cache):
    fn = dbg.integer(dbg.field(coro, "fn"))
    if fn not in cache:
        cache[fn] = Code(dbg, fn)
    return cache[fn]


def where(dbg, coro, code):
    status = dbg.enum(dbg.field(coro, "status"))
    resume_point = dbg.integer(dbg.field(coro, "resume_point"))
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
        text = "at %s:%d" % (dbg.string(dbg.field(coro, "file")), resume_point)
    else:
        point = code.point(resume_point)
        text = "at %s" % point
        location = code.location_of(point)
        if location is not None:
            text += ", %s" % location
    if dbg.integer(dbg.field(coro, "relocating")):
        text += " (reloading)"
    return text


def user_fields(dbg, struct):
    return [(name, value) for name, value in dbg.fields(struct) if not name.startswith("bco__")]


def args_of(dbg, coro, code):
    symbol = code.symbols.get("bco__args")
    if symbol is None:
        return "..."
    struct = dbg.pointee(dbg.symbol_type(symbol))
    args = dbg.at(dbg.integer(dbg.field(coro, "args")), struct)
    return ", ".join(
        "%s=%s" % (name, dbg.format(value, False)) for name, value in user_fields(dbg, args)
    )


def vars_of(dbg, coro, code):
    symbol = code.symbols.get("bco__vars")
    if symbol is None:
        return []
    struct = dbg.pointee(dbg.symbol_type(symbol))
    stack = dbg.address(dbg.field(coro, "stack"))
    align = dbg.alignof(struct)
    offset = (dbg.integer(dbg.field(coro, "bp")) - stack + align - 1) & ~(align - 1)
    values = dbg.at(stack + offset, struct)
    return [(name, dbg.format(value, True)) for name, value in user_fields(dbg, values)]


def has_vars(dbg, coro):
    status = dbg.enum(dbg.field(coro, "status"))
    if status == "BCO_TERMINATED":
        return False
    return status == "BCO_RUNNING" or dbg.integer(dbg.field(coro, "resume_point")) != 0


def print_frame(dbg, level, coro, full, cache):
    try:
        code = code_of(dbg, coro, cache)
        dbg.write("#%-2d %s (%s) %s" % (level, code.name, args_of(dbg, coro, code), where(dbg, coro, code)))
        if full and has_vars(dbg, coro):
            for name, value in vars_of(dbg, coro, code):
                dbg.write("        %s = %s" % (name, value))
    except dbg.error as error:
        dbg.write("#%-2d <%s>" % (level, error))


def print_chain(dbg, root, full, cache):
    chain = []
    coro = root
    while dbg.integer(coro) != 0 and len(chain) < MAX_DEPTH:
        chain.append(coro)
        coro = dbg.field(coro, "subcoro")
    for level, frame in enumerate(reversed(chain)):
        print_frame(dbg, level, frame, full, cache)


def split_full(arg):
    words = arg.split(None, 1)
    if words and words[0] == "-full":
        return True, words[1] if len(words) > 1 else ""
    return False, arg.strip()


def bco_bt(dbg, arg):
    full, expression = split_full(arg)
    if not expression:
        raise Error("Usage: bco bt [-full] CORO")
    print_chain(dbg, dbg.evaluate(expression), full, {})


def bco_group(dbg, arg):
    full, expression = split_full(arg)
    if not expression:
        expression = default_group
    if not expression:
        raise Error("No group given and `bco default-group` is not set")

    group = dbg.evaluate(expression)
    root_type = dbg.lookup_type("bco__root_t")
    cache = {}
    coro = dbg.field(group, "first")
    if dbg.integer(coro) == 0:
        dbg.write("The group is empty.")
    while dbg.integer(coro) != 0:
        dbg.write("coroutine %s" % dbg.format(coro, False))
        print_chain(dbg, coro, full, cache)
        stack = dbg.address(dbg.field(dbg.field(coro, "root"), "stack"))
        coro = dbg.field(dbg.at(stack, root_type), "next")


def bco_default_group(dbg, arg):
    global default_group
    if arg.strip():
        default_group = arg.strip()
    elif default_group:
        dbg.write("`bco group` prints %s by default." % default_group)
    else:
        dbg.write("`bco group` has no default group.")


if gdb is not None:
    from gdb.FrameDecorator import FrameDecorator

    Error = gdb.GdbError

    class Gdb:
        error = gdb.error

        def write(self, text):
            gdb.write(text + "\n")

        def evaluate(self, expression):
            value = gdb.parse_and_eval(expression)
            if value.type.strip_typedefs().code == gdb.TYPE_CODE_PTR:
                return value
            return value.address

        def read(self, address, size):
            try:
                return bytes(gdb.selected_inferior().read_memory(address, size))
            except gdb.MemoryError:
                return None

        def function_at(self, pc):
            block = gdb.block_for_pc(pc)
            top = None
            while block is not None:
                if block.function is not None:
                    top = block
                block = block.superblock
            return top

        def function_name(self, top):
            return top.function.name

        def collect(self, top, symbols, inlined):
            def key_of(block):
                function = block.function
                return (block.start, block.end, function.name if function is not None else None)

            key = key_of(top)
            seen = set()
            for pc in range(top.start, top.end):
                block = gdb.block_for_pc(pc)
                chain = []
                while block is not None and key_of(block) != key:
                    chain.append(block)
                    block = block.superblock
                if block is None:
                    continue
                chain.append(block)
                for member in chain:
                    member_key = key_of(member)
                    if member_key in seen:
                        continue
                    seen.add(member_key)
                    if member.function is not None:
                        inlined.add(member.function.name)
                    for symbol in member:
                        symbols.setdefault(symbol.name, symbol)

        def find_function(self, top, name):
            scope = top.superblock
            while scope is not None:
                for symbol in scope:
                    if symbol.name == name and symbol.is_function:
                        return self.function_at(int(symbol.value().address))
                scope = scope.superblock
            symbol = top.function.symtab.objfile.lookup_global_symbol(name)
            if symbol is None:
                return None
            return self.function_at(int(symbol.value().address))

        def decl(self, symbol):
            return symbol.symtab.filename, symbol.symtab.fullname(), symbol.line

        def symbol_string(self, symbol):
            return symbol.value().string()

        def symbol_type(self, symbol):
            return symbol.type

        def lookup_type(self, name):
            return gdb.lookup_type(name)

        def pointee(self, type):
            return type.target()

        def alignof(self, type):
            return type.alignof

        def at(self, address, type):
            return gdb.Value(address).cast(type.pointer()).dereference()

        def field(self, value, name):
            return value[name]

        def fields(self, value):
            return [(field.name, value[field]) for field in value.type.fields()]

        def integer(self, value):
            return int(value)

        def enum(self, value):
            return str(value)

        def string(self, value):
            return value.string()

        def address(self, value):
            return int(value.address)

        def format(self, value, deep):
            return value.format_string() if deep else value.format_string(max_depth=0)

    class Bco(gdb.Command):
        __doc__ = BCO_HELP

        def __init__(self):
            super().__init__("bco", gdb.COMMAND_STACK, gdb.COMPLETE_NONE, True)

    class BcoBt(gdb.Command):
        __doc__ = BT_HELP

        def __init__(self):
            super().__init__("bco bt", gdb.COMMAND_STACK, gdb.COMPLETE_EXPRESSION)

        def invoke(self, arg, from_tty):
            bco_bt(Gdb(), arg)

    class BcoGroup(gdb.Command):
        __doc__ = GROUP_HELP

        def __init__(self):
            super().__init__("bco group", gdb.COMMAND_STACK, gdb.COMPLETE_EXPRESSION)

        def invoke(self, arg, from_tty):
            bco_group(Gdb(), arg)

    class BcoDefaultGroup(gdb.Command):
        __doc__ = DEFAULT_GROUP_HELP

        def __init__(self):
            super().__init__("bco default-group", gdb.COMMAND_STACK, gdb.COMPLETE_EXPRESSION)

        def invoke(self, arg, from_tty):
            bco_default_group(Gdb(), arg)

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

    Bco()
    BcoBt()
    BcoGroup()
    BcoDefaultGroup()
    FrameFilter()

else:
    NAME_FORMATS = {
        "bco_name_with_args": "${function.name-with-args}",
        "bco_name_without_args": "${function.name-without-args}",
    }
    FORMAT_SETTINGS = ("frame-format", "frame-format-unique", "thread-format")

    class Error(Exception):
        pass

    def format_value(value, depth):
        text = value.GetValue()
        summary = value.GetSummary()
        if text is not None or summary is not None:
            return " ".join(part for part in (text, summary) if part)
        if depth == 0:
            return "{...}"
        return "{%s}" % ", ".join(
            ("%s = " % child.GetName() if child.GetName() else "") + format_value(child, depth - 1)
            for child in value
        )

    class Lldb:
        error = Error

        def __init__(self, exe_ctx, result):
            self.target = exe_ctx.GetTarget()
            self.frame = exe_ctx.GetFrame()
            self.result = result

        def write(self, text):
            self.result.AppendMessage(text)

        def evaluate(self, expression):
            scope = self.frame if self.frame.IsValid() else self.target
            value = scope.EvaluateExpression(expression)
            if not value.GetError().Success():
                raise Error(value.GetError().GetCString())
            return value if value.GetType().IsPointerType() else value.AddressOf()

        def read(self, address, size):
            where = lldb.SBAddress(address, self.target)
            error = lldb.SBError()
            data = self.target.ReadMemory(where, size, error)
            if error.Success():
                return data
            # A core file can lack read-only data, which the binary still has.
            data = where.GetSection().GetSectionData(where.GetOffset(), size)
            return data.ReadRawData(error, 0, data.GetByteSize()) or None

        def function_at(self, pc):
            function = self.target.ResolveLoadAddress(pc).GetFunction()
            return function if function.IsValid() else None

        def function_name(self, top):
            return top.GetName()

        def collect(self, top, symbols, inlined):
            def visit(block):
                for value in block.GetVariables(self.target, True, True, True):
                    symbols.setdefault(value.GetName(), value)
                if block.IsInlined():
                    inlined.add(block.GetInlinedName())
                child = block.GetFirstChild()
                while child.IsValid():
                    visit(child)
                    child = child.GetSibling()

            visit(top.GetBlock())

        def find_function(self, top, name):
            address = top.GetStartAddress()
            unit = address.GetCompileUnit()
            found = None
            for context in address.GetModule().FindFunctions(name, lldb.eFunctionNameTypeFull):
                function = context.GetFunction()
                if not function.IsValid() or function.GetName() != name:
                    continue
                if context.GetCompileUnit() == unit:
                    return function
                found = found or function
            return found

        def decl(self, symbol):
            decl = symbol.GetDeclaration()
            path = decl.GetFileSpec().fullpath
            return path, path, decl.GetLine()

        def symbol_string(self, symbol):
            data = self.read(symbol.GetLoadAddress(), symbol.GetByteSize()) or b""
            return data.split(b"\0", 1)[0].decode(errors="replace")

        def symbol_type(self, symbol):
            return symbol.GetType()

        def lookup_type(self, name):
            return self.target.FindFirstType(name)

        def pointee(self, type):
            return type.GetPointeeType()

        def alignof(self, type):
            return type.GetByteAlign()

        def at(self, address, type):
            return self.target.CreateValueFromAddress(
                "value", lldb.SBAddress(address, self.target), type
            )

        def field(self, value, name):
            return value.GetChildMemberWithName(name)

        def fields(self, value):
            return [(child.GetName(), child) for child in value]

        def integer(self, value):
            if value.GetType().IsPointerType():
                return value.GetValueAsUnsigned()
            return value.GetValueAsSigned()

        def enum(self, value):
            return value.GetValue()

        def string(self, value):
            address = value.GetValueAsUnsigned()
            text = b""
            while b"\0" not in text:
                chunk = self.read(address + len(text), 64)
                if not chunk:
                    break
                text += chunk
            return text.split(b"\0", 1)[0].decode(errors="replace")

        def address(self, value):
            return value.GetLoadAddress()

        def format(self, value, deep):
            return format_value(value, MAX_DEPTH if deep else 0)

    class Command:
        def __init__(self, debugger, internal_dict):
            pass

        def __call__(self, debugger, command, exe_ctx, result):
            try:
                self.run(Lldb(exe_ctx, result), command)
            except Error as error:
                result.SetError(str(error))

        def get_short_help(self):
            return self.help.split("\n", 1)[0]

        def get_long_help(self):
            return self.help

    class BcoBt(Command):
        help = BT_HELP

        def run(self, dbg, command):
            bco_bt(dbg, command)

    class BcoGroup(Command):
        help = GROUP_HELP

        def run(self, dbg, command):
            bco_group(dbg, command)

    class BcoDefaultGroup(Command):
        help = DEFAULT_GROUP_HELP

        def run(self, dbg, command):
            bco_default_group(dbg, command)

    class BcoPlumbing:
        def get_recognized_arguments(self, frame):
            return []

        def should_hide(self, frame):
            return True

    def trimmed(format):
        def function(frame, internal_dict):
            stream = lldb.SBStream()
            frame.GetDescriptionWithFormat(lldb.SBFormat(format, lldb.SBError()), stream)
            name = stream.GetData().rstrip("\n")
            return name[len(BODY_PREFIX):] if name.startswith(BODY_PREFIX) else name

        return function

    for function, format in NAME_FORMATS.items():
        globals()[function] = trimmed(format)

    # The file is executed in lldb's script namespace, not imported, so lldb finds
    # the classes and functions below by their bare names.
    lldb.debugger.HandleCommand(
        "command container add -o -h '%s' bco" % BCO_HELP.split("\n", 1)[0]
    )
    for name, command in (
        ("bt", BcoBt),
        ("group", BcoGroup),
        ("default-group", BcoDefaultGroup),
    ):
        lldb.debugger.HandleCommand(
            "command script add -o -c %s bco %s" % (command.__name__, name)
        )

    if not globals().get("bco_plumbing_hidden"):
        bco_plumbing_hidden = True
        lldb.debugger.HandleCommand(
            "frame recognizer add -l BcoPlumbing -f false -x -s '.*' -n '^(bco_resume|%s.*)$'"
            % WRAPPER_PREFIX
        )

    # A recognizer can hide a frame but not rename it, so the function name
    # in lldb's frame formats is routed through `trimmed` instead.
    instance = lldb.debugger.GetInstanceName()
    for setting in FORMAT_SETTINGS:
        text = lldb.SBDebugger.GetInternalVariableValue(setting, instance).GetStringAtIndex(0)
        for function, format in NAME_FORMATS.items():
            text = text.replace(format, "${script.frame:%s}" % function)
        lldb.SBDebugger.SetInternalVariable(setting, text, instance)
