# Security policy

Please report vulnerabilities privately through
[GitHub's report form](https://github.com/rob-seiler/luaembed/security/advisories/new),
not as a public issue. A script and the host code that show the problem help
most.

Fixes go into the latest release only.

A vulnerability is a script that gets around a protection LuaEmbed documents
in [Limits, policies and untrusted scripts](docs/untrusted-scripts.md), or
that corrupts the host's memory. What a script does with functions and
libraries the host gave it on purpose is not.
