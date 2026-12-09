#!/usr/bin/env python3
import argparse
import json
import pathlib
import shlex

DROP_ONE = {"-MD", "-MMD", "-MP", "-MG", "-fmodules-ts", "-Winvalid-pch"}
DROP_NEXT = {
    "-MF", "-MT", "-MQ", "-fdeps-format", "-fdeps-file", "-fdeps-target",
    "-fdep-format", "-fdep-file", "-fdep-output", "-fmodule-mapper",
}
DROP_PREFIX = tuple(f"{flag}=" for flag in DROP_NEXT)


def clean(args: list[str]) -> list[str]:
    out = []
    index = 0
    while index < len(args):
        arg = args[index]
        if arg in DROP_ONE:
            index += 1
        elif arg in DROP_NEXT:
            index += 2
        elif arg.startswith(DROP_PREFIX):
            index += 1
        else:
            out.append(arg)
            index += 1
    return out


def source_path(entry: dict) -> pathlib.Path:
    path = pathlib.Path(entry["file"])
    if not path.is_absolute():
        path = pathlib.Path(entry["directory"]) / path
    return path.resolve()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("input")
    parser.add_argument("output")
    parser.add_argument("--root", default=".")
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    source_root = root / "src"
    database = json.loads(pathlib.Path(args.input).read_text())
    selected = {}
    for entry in database:
        path = source_path(entry)
        if path.suffix not in {".c", ".cpp"} or source_root not in path.parents:
            continue
        item = dict(entry)
        if "arguments" in item:
            item["arguments"] = clean(item["arguments"])
        else:
            item["command"] = shlex.join(clean(shlex.split(item["command"])))
        selected[str(path)] = item

    expected = {str(path.resolve()) for suffix in ("*.c", "*.cpp") for path in source_root.rglob(suffix)}
    missing = sorted(expected - selected.keys())
    extra = sorted(selected.keys() - expected)
    if missing or extra:
        if missing:
            print("MISSING:", *missing, sep="\n")
        if extra:
            print("EXTRA:", *extra, sep="\n")
        raise SystemExit(1)

    pathlib.Path(args.output).write_text(json.dumps(list(selected.values()), indent=2) + "\n")
    print(f"PVS sources: {len(selected)}/{len(expected)}")


if __name__ == "__main__":
    main()
