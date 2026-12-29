# Symbolicating an iOS crash

1. Match the binary to the dSYM. Prefer the image UUID from the report and
   `dwarfdump --uuid <bundle.dSYM>`. A build timestamp can narrow the candidate
   [release runs](CI_CD.md#workflows) but cannot establish an exact match.
   For a tag build look for the `Decenza-iOS-dSYMs` artifact. Check whether
   the frame belongs to the app or widget.
2. Use the architecture and runtime image load address from the report.
   If a stripped Decenza log lacks the load address, use `nm -n` on the DWARF
   binary to locate a known symbol. Subtract its reported offset and link-time
   address from its runtime frame address to recover the slide. Verify with a
   second anchor. Add the slide to the image’s preferred base for the load address.
3. For a manual lookup use `atos -o <DWARF-binary> -arch arm64 -l <load-address> <addresses>`
   for an arm64 image. A saved return address can sit just beyond a function.
   Check the preceding byte for that frame. Preserve the actual faulting PC.

A nearest exported symbol with a huge offset can be unrelated to the fault.
Separate crash-handler frames from the faulting thread and check callers for
folded symbols. A stack in static destruction describes a termination path.
Establish when the process exited before attributing it to a visible action.
