"""Evaluate model-authored predicates on registered DSC signal fields."""

import ast
import operator


OPS = {
    ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul,
    ast.Eq: operator.eq, ast.NotEq: operator.ne, ast.Lt: operator.lt,
    ast.LtE: operator.le, ast.Gt: operator.gt, ast.GtE: operator.ge,
}


ARITHMETIC_FUNCTIONS = {"abs": (1, abs), "min": (2, min), "max": (2, max)}


ALLOWED = (ast.Expression, ast.BoolOp, ast.Compare, ast.BinOp, ast.UnaryOp, ast.Call,
           ast.Load, ast.Name, ast.Constant, ast.And, ast.Or, ast.Not, ast.USub, ast.FloorDiv, ast.Mod,
           *OPS)


def expression(text, fields, *, allow_constant_trigger=False):
    if not isinstance(text, str) or not 0 < len(text) <= 400:
        raise ValueError("Write each check as a short expression.")
    tree = ast.parse(text, mode="eval")
    nodes = list(ast.walk(tree))
    if len(nodes) > 90:
        raise ValueError(f"Expression has {len(nodes)} syntax nodes, maximum 90. Split long expressions into smaller checks.")
    if any(not isinstance(node, ALLOWED) for node in nodes):
        raise ValueError("Use only comparisons, booleans and bounded arithmetic on registered fields.")
    if any(isinstance(node, ast.Constant) and (type(node.value) not in {bool, int}
                                                or abs(node.value) > 1_000_000) for node in nodes):
        raise ValueError("Use boolean or small integer literals.")
    function_names = set()
    for node in nodes:
        if not isinstance(node, ast.Call):
            continue
        if not isinstance(node.func, ast.Name) or node.keywords:
            raise ValueError("Use only registered arithmetic functions.")
        name = node.func.id
        arity = 1 if name == "pow2" else ARITHMETIC_FUNCTIONS.get(name, (0, None))[0]
        if not arity or len(node.args) != arity:
            raise ValueError("Use abs(x), min(x,y), max(x,y) or pow2(n).")
        function_names.add(node.func)
    names = {node.id for node in nodes if isinstance(node, ast.Name) and node not in function_names}
    constant_trigger = allow_constant_trigger and isinstance(tree.body, ast.Constant) and tree.body.value is True
    if (not names and not constant_trigger) or names - fields:
        raise ValueError(f"Use registered observations in every expression. Unknown: {sorted(names-fields)}")
    return tree.body


def evaluate(node, sample):
    if isinstance(node, ast.Name):
        return sample[node.id]
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.BoolOp):
        values = (evaluate(value, sample) for value in node.values)
        return all(values) if isinstance(node.op, ast.And) else any(values)
    if isinstance(node, ast.UnaryOp):
        value = evaluate(node.operand, sample)
        return not value if isinstance(node.op, ast.Not) else -value
    if isinstance(node, ast.Call):
        arguments = [evaluate(value, sample) for value in node.args]
        if node.func.id == "pow2":
            exponent, = arguments
            if type(exponent) is not int or not 0 <= exponent <= 30:
                raise ValueError("pow2 exponent must be an integer from 0 through 30.")
            return 1 << exponent
        return ARITHMETIC_FUNCTIONS[node.func.id][1](*arguments)
    if isinstance(node, ast.BinOp):
        left, right = evaluate(node.left, sample), evaluate(node.right, sample)
        if isinstance(node.op, (ast.FloorDiv, ast.Mod)):
            if right <= 0:
                raise ValueError("Integer division and remainder require a positive denominator.")
            return left // right if isinstance(node.op, ast.FloorDiv) else left % right
        return OPS[type(node.op)](left, right)
    if isinstance(node, ast.Compare):
        left = evaluate(node.left, sample)
        for op, other in zip(node.ops, node.comparators, strict=True):
            right = evaluate(other, sample)
            if not OPS[type(op)](left, right):
                return False
            left = right
        return True
    raise ValueError("Unregistered expression.")
