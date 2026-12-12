"""CLI for importing, linking and testing fixed-address modules."""
from argparse import ArgumentParser
from pathlib import Path

from .layout import C_SOURCES
from .link import link
from .stock import extract


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    actions = parser.add_subparsers(dest="action", required=True)
    actions.add_parser("import").add_argument("image", type=Path)
    actions.add_parser("link").add_argument("adapters", nargs="*", choices=sorted(C_SOURCES))
    actions.add_parser("check")
    args = parser.parse_args()
    try:
        if args.action == "import":
            extract(args.folder, args.image)
        elif args.action == "link":
            link(args.folder, set(args.adapters))
        else:
            from .check import check
            check(args.folder)
    except (ValueError, FileNotFoundError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
