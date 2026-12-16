"""starkcard CLI (ADR-0039): check, show and export --json. Run from tools/:

    python3 -m starkcard check FILE...
    python3 -m starkcard show FILE
    python3 -m starkcard export --json FILE...
"""
import argparse
import json
import sys

from .errors import ParseError
from .registry import detect, parse


def _read(path):
    with open(path, "r", encoding="latin-1") as f:
        return f.read()


def _one(path):
    """(result_dict_or_None, error_str_or_None)."""
    try:
        return parse(_read(path)), None
    except FileNotFoundError:
        return None, "no such file"
    except OSError as e:
        return None, "cannot read: %s" % e.strerror
    except ParseError as e:
        return None, str(e)


def cmd_check(paths):
    bad = 0
    for path in paths:
        result, err = _one(path)
        if err is None:
            print("OK   %s  (%s)" % (path, result["format"]))
        else:
            print("FAIL %s  %s" % (path, err), file=sys.stderr)
            bad += 1
    return 1 if bad else 0


def cmd_show(path):
    result, err = _one(path)
    if err is not None:
        print("FAIL %s  %s" % (path, err), file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2, ensure_ascii=False))
    return 0


def cmd_export(paths):
    out, bad = [], 0
    for path in paths:
        result, err = _one(path)
        if err is None:
            out.append({"file": path, **result})
        else:
            out.append({"file": path, "error": err})
            bad += 1
    print(json.dumps(out, indent=2, ensure_ascii=False))
    return 1 if bad else 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog="starkcard", description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("check", help="exit 1 if any file is invalid")
    p.add_argument("files", nargs="+")
    p = sub.add_parser("show", help="parse one file and print it as JSON")
    p.add_argument("file")
    p = sub.add_parser("export", help="parse files and print a JSON array")
    p.add_argument("--json", action="store_true", help="JSON output (the only form)")
    p.add_argument("files", nargs="+")
    args = ap.parse_args(argv)
    if args.cmd == "check":
        return cmd_check(args.files)
    if args.cmd == "show":
        return cmd_show(args.file)
    return cmd_export(args.files)


if __name__ == "__main__":
    sys.exit(main())
