# Security

**Only open and replay traces from sources you trust**, as you would only run
programs from sources you trust.

A trace is in effect a program: a list of graphics API calls, with their
parameters and data, which replaying makes on your machine.  apitrace can't
protect against malicious ones:

* OpenGL and Direct3D weren't designed to withstand malicious parameters.  Many
  calls take pointers, sizes, offsets and strides that the API or the driver
  trusts, so a trace can make them read or write out of bounds.
* Replaying must repeat what the application did, including its mistakes, so
  apitrace can't reject every call that looks wrong.  Telling the harmful ones
  apart would mean validating every parameter of every call against all of the
  API's state.

Hardening the code that parses traces wouldn't change this, as a perfectly
well-formed trace can still misuse the API.

If you must replay a trace that you don't trust, do it on a machine or virtual
machine that you can afford to lose, without access to anything of value.

## Reporting problems

Crashes and memory errors caused by corrupted or malicious traces are ordinary
bugs, not vulnerabilities.  Please report them as [any other
bug](BUGS.markdown).
