"""Evaluate bounded Python-subset scripts for canvas_batch."""

from __future__ import annotations

import ast
from typing import Any

MAX_SCRIPT_STEPS = 250
MAX_SCRIPT_LOOP_ITEMS = 64
MAX_SCRIPT_VALUE_SIZE = 512 * 1024
MAX_SCRIPT_COLLECTION_ITEMS = 4096
_SCRIPT_METHODS = {
    str: {"strip", "lstrip", "rstrip", "lower", "upper", "replace", "split", "splitlines", "join",
          "startswith", "endswith", "find"},
    list: {"append", "extend"},
    dict: {"get", "keys", "values", "items"},
}
_SCRIPT_COMPARISONS = {
    ast.Eq: lambda a, b: a == b,
    ast.NotEq: lambda a, b: a != b,
    ast.Lt: lambda a, b: a < b,
    ast.LtE: lambda a, b: a <= b,
    ast.Gt: lambda a, b: a > b,
    ast.GtE: lambda a, b: a >= b,
    ast.In: lambda a, b: a in b,
    ast.NotIn: lambda a, b: a not in b,
}


class CanvasScriptError(ValueError):
    """A script used unsupported syntax or exceeded an evaluation limit."""


def _script_value_size(value: Any) -> int:
    """Bound the expanded value, including repeated references and cycles."""
    remaining_items = MAX_SCRIPT_COLLECTION_ITEMS
    remaining_size = MAX_SCRIPT_VALUE_SIZE

    def visit(item: Any, depth: int) -> None:
        nonlocal remaining_items, remaining_size
        remaining_items -= 1
        remaining_size -= 8
        if remaining_items < 0 or remaining_size < 0 or depth > 16:
            raise CanvasScriptError("Script intermediate value exceeds its size or nesting limit")
        kind = type(item)
        if kind is str:
            if len(item) > remaining_size:
                raise CanvasScriptError("Script intermediate value exceeds its size limit")
            remaining_size -= len(item.encode("utf-8"))
        elif kind is int:
            if item.bit_length() > 256:
                raise CanvasScriptError("Script integer exceeds 256 bits")
        elif kind is list or kind is tuple:
            for part in item:
                visit(part, depth + 1)
        elif kind is dict:
            for key, part in item.items():
                visit(key, depth + 1)
                visit(part, depth + 1)
        elif kind not in (bool, float, range, type(None)):
            raise CanvasScriptError(f"Unsupported script value type: {kind.__name__}")
        if remaining_size < 0:
            raise CanvasScriptError("Script intermediate value exceeds its size limit")

    visit(value, 0)
    return MAX_SCRIPT_VALUE_SIZE - remaining_size


def _script_items(value: Any, limit: int) -> list[Any]:
    if type(value) not in (str, list, tuple, dict, range):
        raise CanvasScriptError("Script operation requires an iterable value")
    if len(value) > limit:
        raise CanvasScriptError(f"Script iteration exceeds {limit} items")
    return list(value)


def _script_identifier(node: ast.AST) -> str:
    if not isinstance(node, ast.Name) or node.id.startswith("_"):
        raise CanvasScriptError("Script assignments and loop targets require public identifiers")
    return node.id


def evaluate_script(script: Any, operations: dict[str, Any]) -> int:
    """Execute the supported AST subset using only the supplied Canvas callbacks."""
    if not isinstance(script, str) or not script.strip():
        raise CanvasScriptError("script must be a non-empty Python-subset string")
    try:
        if len(script) > 16384 or len(script.encode("utf-8")) > 16384:
            raise CanvasScriptError("script exceeds 16 KiB limit")
        tree = ast.parse(script, mode="exec")
    except SyntaxError as exc:
        raise CanvasScriptError(f"SyntaxError in script (line {exc.lineno}): {exc.msg}") from exc
    except UnicodeError as exc:
        raise CanvasScriptError("script must be valid UTF-8") from exc

    variables: dict[str, Any] = {}
    steps = 0
    calls = 0

    def tick() -> None:
        nonlocal steps
        steps += 1
        if steps > MAX_SCRIPT_STEPS:
            raise CanvasScriptError(f"canvas_batch script exceeded {MAX_SCRIPT_STEPS} AST steps")

    def binary(op: ast.operator, left: Any, right: Any) -> Any:
        if isinstance(op, ast.Add):
            return left + right
        if isinstance(op, ast.Sub):
            return left - right
        if isinstance(op, ast.Mult):
            if type(right) in (str, list, tuple):
                left, right = right, left
            if type(left) in (str, list, tuple) and type(right) is int:
                if left and right > MAX_SCRIPT_VALUE_SIZE // _script_value_size(left):
                    raise CanvasScriptError("Script sequence repetition exceeds its size limit")
                if type(left) in (list, tuple) and len(left) * right > MAX_SCRIPT_COLLECTION_ITEMS:
                    raise CanvasScriptError("Script sequence repetition exceeds its item limit")
            return left * right
        raise CanvasScriptError(f"Unsupported binary operator: {type(op).__name__}")

    def text(value: Any) -> str:
        if type(value) is str:
            return value
        # Container representations can escape characters and expand shared references.
        if _script_value_size(value) > MAX_SCRIPT_VALUE_SIZE // 12:
            raise CanvasScriptError("Script value is too large to format")
        return str(value)

    def string_method(receiver: str, name: str, args: list[Any], kwargs: dict[str, Any]) -> Any:
        if name == "replace":
            if len(args) not in (2, 3) or type(args[0]) is not str or type(args[1]) is not str:
                raise CanvasScriptError("Script replace requires two strings and an optional count")
            occurrences = receiver.count(args[0])
            count = args[2] if len(args) == 3 else kwargs.get("count", -1)
            if count >= 0:
                occurrences = min(occurrences, count)
            if len(receiver) + occurrences * (len(args[1]) - len(args[0])) > MAX_SCRIPT_VALUE_SIZE:
                raise CanvasScriptError("Script replace exceeds its size limit")
        elif name == "join" and len(args) == 1:
            items = _script_items(args[0], MAX_SCRIPT_COLLECTION_ITEMS)
            if items and all(type(item) is str for item in items):
                size = sum(map(len, items)) + len(receiver) * (len(items) - 1)
                if size > MAX_SCRIPT_VALUE_SIZE:
                    raise CanvasScriptError("Script join exceeds its size limit")
            args = [items]
        elif name == "split" and len(args) <= 2 and not kwargs:
            separator = args[0] if args else None
            maxsplit = args[1] if len(args) == 2 else -1
            limit = MAX_SCRIPT_COLLECTION_ITEMS
            bounded_split = limit if maxsplit < 0 else min(maxsplit, limit)
            return receiver.split(separator, bounded_split)
        return getattr(receiver, name)(*args, **kwargs)

    def call(node: ast.Call) -> Any:
        nonlocal calls
        args = [expression(arg) for arg in node.args]
        kwargs = {}
        for keyword in node.keywords:
            if keyword.arg is None or keyword.arg in kwargs:
                raise CanvasScriptError("Script calls require unique, named keywords")
            kwargs[keyword.arg] = expression(keyword.value)
        func = node.func
        if isinstance(func, ast.Attribute):
            receiver = expression(func.value)
            kind = type(receiver)
            name = func.attr
            if name not in _SCRIPT_METHODS.get(kind, ()):
                raise CanvasScriptError(f"Disallowed method {name!r} on {kind.__name__}")
            if kind is str:
                return string_method(receiver, name, args, kwargs)
            if kind is list and name == "extend" and len(args) == 1:
                args = [_script_items(args[0], MAX_SCRIPT_COLLECTION_ITEMS - len(receiver))]
            result = getattr(receiver, name)(*args, **kwargs)
            _script_value_size(receiver)
            if kind is dict and name in ("keys", "values", "items"):
                return list(result)
            return result
        if not isinstance(func, ast.Name) or func.id in variables:
            raise CanvasScriptError("Script calls require a Canvas operation or supported function")
        name = func.id
        if name in operations:
            calls += 1
            if calls > 32:
                raise CanvasScriptError("Script exceeds 32 Canvas calls")
            if name == "print":
                parts = [text(arg) for arg in args]
                if sum(map(len, parts)) + len(parts) > MAX_SCRIPT_VALUE_SIZE:
                    raise CanvasScriptError("Script print exceeds its size limit")
                args = parts
            return operations[name](*args, **kwargs)
        if name == "range":
            result = range(*args, **kwargs)
            if len(result) > MAX_SCRIPT_COLLECTION_ITEMS:
                raise CanvasScriptError("Script range exceeds its item limit")
            return result
        if name in ("enumerate", "sorted", "list") and args:
            args[0] = _script_items(args[0], MAX_SCRIPT_COLLECTION_ITEMS)
        if name == "enumerate":
            return list(enumerate(*args, **kwargs))
        if name == "str" and len(args) == 1 and not kwargs:
            return text(args[0])
        if name == "int" and args and type(args[0]) is str and len(args[0]) > 1024:
            raise CanvasScriptError("Script integer input exceeds its size limit")
        builtins = {"len": len, "sorted": sorted, "min": min, "max": max, "str": str,
                    "int": int, "bool": bool, "list": list, "dict": dict}
        if name in builtins:
            return builtins[name](*args, **kwargs)
        raise CanvasScriptError(f"Unknown script function: {name!r}")

    def expression(node: ast.AST) -> Any:
        tick()
        value = eval_node(node)
        _script_value_size(value)
        return value

    def eval_node(node: ast.AST) -> Any:
        if isinstance(node, ast.Constant):
            return node.value
        if isinstance(node, ast.Name):
            if node.id in variables:
                return variables[node.id]
            raise CanvasScriptError(f"Unknown script name: {node.id!r}")
        if isinstance(node, ast.List):
            return [expression(item) for item in node.elts]
        if isinstance(node, ast.Tuple):
            return tuple(expression(item) for item in node.elts)
        if isinstance(node, ast.Dict):
            if any(key is None for key in node.keys):
                raise CanvasScriptError("Script dictionaries do not support unpacking")
            return {expression(key): expression(value) for key, value in zip(node.keys, node.values)}
        if isinstance(node, ast.JoinedStr):
            parts = [text(expression(part)) for part in node.values]
            if sum(map(len, parts)) > MAX_SCRIPT_VALUE_SIZE:
                raise CanvasScriptError("Script string exceeds its size limit")
            return "".join(parts)
        if isinstance(node, ast.FormattedValue) and node.format_spec is None and node.conversion == -1:
            return expression(node.value)
        if isinstance(node, ast.Subscript):
            receiver = expression(node.value)
            index = node.slice
            if isinstance(index, ast.Slice):
                bounds = [expression(bound) if bound is not None else None
                          for bound in (index.lower, index.upper, index.step)]
                return receiver[slice(*bounds)]
            return receiver[expression(index)]
        if isinstance(node, ast.UnaryOp):
            value = expression(node.operand)
            if isinstance(node.op, ast.Not):
                return not value
            if isinstance(node.op, ast.USub):
                return -value
        if isinstance(node, ast.BoolOp):
            for part in node.values:
                value = expression(part)
                if bool(value) == isinstance(node.op, ast.Or):
                    break
            return value
        if isinstance(node, ast.Compare):
            left = expression(node.left)
            for op, right_node in zip(node.ops, node.comparators):
                compare = _SCRIPT_COMPARISONS.get(type(op))
                if compare is None:
                    raise CanvasScriptError(f"Unsupported script comparison: {type(op).__name__}")
                right = expression(right_node)
                if not compare(left, right):
                    return False
                left = right
            return True
        if isinstance(node, ast.BinOp):
            return binary(node.op, expression(node.left), expression(node.right))
        if isinstance(node, ast.ListComp):
            if len(node.generators) != 1 or node.generators[0].is_async:
                raise CanvasScriptError("Only single synchronous list comprehensions are allowed")
            generator = node.generators[0]
            name = _script_identifier(generator.target)
            items = _script_items(expression(generator.iter), MAX_SCRIPT_LOOP_ITEMS)
            missing = object()
            previous = variables.get(name, missing)
            try:
                result = []
                for item in items:
                    tick()
                    variables[name] = item
                    if all(expression(test) for test in generator.ifs):
                        result.append(expression(node.elt))
                return result
            finally:
                if previous is missing:
                    del variables[name]
                else:
                    variables[name] = previous
        if isinstance(node, ast.Call):
            return call(node)
        raise CanvasScriptError(f"Disallowed AST expression node in canvas script: {type(node).__name__}")

    def statements(nodes: list[ast.stmt]) -> None:
        for node in nodes:
            tick()
            if isinstance(node, ast.Assign) and len(node.targets) == 1:
                variables[_script_identifier(node.targets[0])] = expression(node.value)
            elif isinstance(node, ast.AugAssign) and isinstance(node.op, (ast.Add, ast.Sub)):
                name = _script_identifier(node.target)
                result = binary(node.op, expression(node.target), expression(node.value))
                _script_value_size(result)
                variables[name] = result
            elif isinstance(node, ast.Expr):
                expression(node.value)
            elif isinstance(node, ast.If):
                statements(node.body if expression(node.test) else node.orelse)
            elif isinstance(node, ast.For) and not node.orelse:
                target = node.target
                names = [_script_identifier(item) for item in target.elts] if isinstance(target, ast.Tuple) else [_script_identifier(target)]
                for item in _script_items(expression(node.iter), MAX_SCRIPT_LOOP_ITEMS):
                    tick()
                    values = _script_items(item, len(names)) if isinstance(target, ast.Tuple) else [item]
                    if len(values) != len(names):
                        raise CanvasScriptError("Tuple unpack mismatch in script for-loop")
                    variables.update(zip(names, values))
                    statements(node.body)
            else:
                raise CanvasScriptError(f"Disallowed statement in canvas script: {type(node).__name__}")

    try:
        statements(tree.body)
    except CanvasScriptError:
        raise
    except (TypeError, ValueError, LookupError, OverflowError, RecursionError) as exc:
        raise CanvasScriptError(f"Invalid script operation: {exc}") from exc
    return steps

