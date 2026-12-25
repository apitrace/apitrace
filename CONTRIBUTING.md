# Contributing to apitrace

apitrace's maintainer has little time for it, so the easier a report or change
is to verify, the likelier it is to be addressed.

## Reporting bugs

Please read [Reporting bugs](docs/BUGS.markdown) first.  It lists the known
issues, and explains what to include: usually the versions of apitrace, the
operating system and the graphics driver, and a trace or program that
reproduces the problem.

## Changing the code

* [docs/INSTALL.markdown](docs/INSTALL.markdown) explains how to build.
* [docs/HACKING.markdown](docs/HACKING.markdown) describes the architecture, the
  coding style and the commit policy.
* [AGENTS.md](AGENTS.md) has a summary of the source layout and of how to
  build and run the tests.  It's meant for coding agents, but is useful to people
  too.

Before opening a pull request:

* run the tests on at least one platform (`ci/build-linux.sh` on Linux);
* add a test when practical, preferably one that fails without the change;
* keep each commit to a single concern, and explain why in its message.

The pull request is then built and tested on Linux, Windows and macOS.  For new
contributors this only starts once the maintainer approves it.
