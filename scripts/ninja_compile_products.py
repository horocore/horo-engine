"""Find declared custom-command files that can appear before Ninja compilation."""
from __future__ import annotations

from collections.abc import Iterable, Sequence
import os
from pathlib import Path
import subprocess
import tempfile

import dev


def graph_with_custom_products(directory: Path, ninja: Path, targets: Sequence[str]) -> str:
    products = subprocess.check_output(
        [str(ninja), "-t", "targets", "rule", "CUSTOM_COMMAND"], cwd=directory, encoding="utf-8",
    ).splitlines()
    # Ninja can print edges to sibling outputs without reporting their names.
    # Include every custom-command output as a root, then walk only the edges
    # before the requested compiler outputs.
    with tempfile.TemporaryDirectory(prefix="horo-ninja-products-") as temporary:
        manifest = Path(temporary) / "products.ninja"
        root = "__horo_compile_products__"
        output_paths = " ".join(dev._ninja_manifest_path(Path(path).as_posix()) for path in products)
        manifest.write_text(f"include build.ninja\nbuild {root}: phony {output_paths}\n", encoding="utf-8")
        return subprocess.check_output([str(ninja), "-f", str(manifest), "-t", "graph", *targets, root],
                                       cwd=directory, encoding="utf-8")


def output_path(directory: Path, label: str) -> str:
    path = Path(os.path.normpath(directory / label))
    if path == directory or not path.is_relative_to(directory):
        raise ValueError(f"compile preparation produces a path outside the build tree: {label}")
    return Path(os.path.normcase(path.relative_to(directory))).as_posix()


def compiler_products(directory: Path, ninja: Path, targets: Sequence[str], outputs: Iterable[str]) -> list[str]:
    graph = graph_with_custom_products(directory, ninja, targets)
    paths, rules, downstream = dev._parse_ninja_impact_graph(graph, strict=True)
    upstream = dev._ninja_impact_prerequisites(downstream)
    selected = set(outputs)
    nodes = {path: node for node, path in paths.items() if path in selected}
    if nodes.keys() != selected:
        raise ValueError("the Ninja product graph does not cover every compiler output")

    products: set[str] = set()
    visited: set[str] = set()
    pending = list(nodes.values())
    while pending:
        node = pending.pop()
        if node in visited:
            continue
        visited.add(node)
        pending.extend(upstream.get(node, ()))
        if rules.get(node) == "CUSTOM_COMMAND":
            siblings = [node] if node in paths else downstream.get(node, ())
            if not siblings or any(sibling not in paths for sibling in siblings):
                raise ValueError("the Ninja graph does not name every custom-command sibling output")
            products.update(output_path(directory, paths[sibling]) for sibling in siblings)
    return sorted(products)


def require_materialized(directory: Path, products: Sequence[str], snapshot: dev._ImpactSnapshot) -> None:
    snapshot.watch(directory, products)
    for path in products:
        file = directory / path
        if file.resolve() != file or not file.is_file():
            raise ValueError(f"compiler prerequisite product is missing or is not a regular build-tree file: {path}")
