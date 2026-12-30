"""Compile the public C snippets as separate, usable translation units."""
import os
import pathlib
import re
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]


def snippets(file):
    return re.findall(r"^```c\n(.*?)^```$", (root / file).read_text(encoding="utf8"), re.M | re.S)


def check(name, body, std="c99"):
    subprocess.run(
        [os.environ.get("CC", "cc"), f"-std={std}", "-Isrc", "-I", tmp, "-x", "c",
         "-Wall", "-Wextra", "-Werror", "-pedantic-errors", "-fsyntax-only", "-"],
        input=body, text=True, cwd=root, check=True,
    )
    print(f"{name} ({std}) passed")


with tempfile.TemporaryDirectory() as tmp:
    shared, sender, receiver = snippets("README.md")
    (pathlib.Path(tmp) / "fields.h").write_text(shared, encoding="utf8")
    check("sender", sender)
    check("receiver", receiver)
    schema, data, inferred, batch, server, client = snippets("docs/fields.md")
    (pathlib.Path(tmp) / "my_schema.h").write_text(schema, encoding="utf8")
    check("fields and batch", data + batch)
    check("inference", inferred, "c11")
    check("command server", server)
    check("command client", client)
    check("multi-link", "\n".join(snippets("docs/multi-link.md")))
    check("preflight", "\n".join(snippets("docs/porting.md")))
