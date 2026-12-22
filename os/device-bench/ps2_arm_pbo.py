"""Make a private 16 MiB upload-buffer trial copy of the pinned Linux ARM64 nightly.

Use ps2_arm_pbo.patch when compiling from source. Optional threaded IOP
experiments are restricted to the same 30f990c113 binary.
"""
import argparse
from hashlib import sha256
from pathlib import Path

STOCK = "32b989ef55843f9b937e9af2a2c074ad8d4dbf8ee192935d5daafa19a3d54eb5"
TRIAL = "cce11a1f364a42f224d3bd7ff02f518047b6b6a654977d944f37d3d9cfb16622"
IOP_TRIAL = "62459d4a49f4bde72d9ee424ab03dc710705adf6b77805cb60c5ea81caa156a6"
SLICE_TRIALS = {
    2048: "589f375c2a942095cde5a654367bb063fa1bc97500a30b94d78ed548c4c171bd",
    8192: "143f92fcde8d33256857263872b5bba0e5df96f6ecbd13af88013ee6c348da83",
}


def make_trial(original, *, iop4=False, min_slice=0, omit_reply_stats=False, event_gap=3072):
    if event_gap != 3072 and (event_gap != 3840 or not iop4 or min_slice or omit_reply_stats):
        raise ValueError("3840-cycle event trial requires --iop4 alone")
    if omit_reply_stats and (not iop4 or min_slice):
        raise ValueError("reply accounting trial requires --iop4 and default slice size")
    if min_slice and (not iop4 or min_slice not in SLICE_TRIALS):
        raise ValueError("minimum slice requires --iop4 and 2048 or 8192 EE cycles")
    if sha256(original).hexdigest() != STOCK:
        raise ValueError("expected the unmodified ARMSX2 Linux ARM64 30f990c113 nightly")
    # GLStreamBuffer::Create(GL_PIXEL_UNPACK_BUFFER, TEXTURE_UPLOAD_BUFFER_SIZE).
    # Preserve the target (w0 = 0x88ec) and call. Only the w1 size changes.
    allocation = bytes.fromhex("801d9152 0100a152 fbe5ff97")
    smaller = bytes.fromhex("801d9152 0120a052 fbe5ff97")
    trial = original.replace(allocation, smaller, 1)
    if sha256(trial).hexdigest() != TRIAL:
        raise ValueError("unexpected trial output")
    if iop4:
        # ps2_arm_iop4.patch for the same pinned build. ResolveMode has one
        # out-of-line copy and five inlined copies. Each extracts vuThread
        # (bit 4) then adds 5 (EE + GS + IOP + two spares). Add 3 instead.
        # Keep the VM exclusions and minimum performance-core check intact.
        old = bytes.fromhex("08110453 08150011")
        new = bytes.fromhex("08110453 080d0011")
        if trial.count(old) != 6:
            raise ValueError("unexpected ResolveMode code")
        trial = trial.replace(old, new)
        if sha256(trial).hexdigest() != IOP_TRIAL:
            raise ValueError("unexpected IOP trial output")
        if event_gap == 3840:
            # Threaded _cpuEventTest_Shared only. Change the initial fallback
            # deadline, leaving cpuSetNextEvent and IOP lag bounds intact.
            offset = 0x182b998
            if trial[offset:offset+4] != bytes.fromhex("69023091"):
                raise ValueError("unexpected threaded EE deadline")
            trial = trial[:offset] + bytes.fromhex("69023c91") + trial[offset+4:]
            if sha256(trial).hexdigest() != "b088200bd9584f01cef6f385c3d7d954c177249f7181754859f98ea03440aded":
                raise ValueError("unexpected EE deadline trial output")
        if omit_reply_stats:
            # Threaded _cpuEventTest_Shared, inlined Thread::NoteEventTest.
            # Skip only the call to ReplyMonitor::OnEventTest. Its idle
            # history is diagnostic and will no longer yield valid stats.
            offset = 0x182ba30
            if trial[offset:offset+4] != bytes.fromhex("c783fd97"):
                raise ValueError("unexpected reply monitor call")
            trial = trial[:offset] + bytes.fromhex("1f2003d5") + trial[offset+4:]
            if sha256(trial).hexdigest() != "e622f94296b1c340cbcf607e4d4aeb93f63b477b7348698a1f7553db5a71b4a0":
                raise ValueError("unexpected reply monitor trial output")
        if min_slice:
            # MakeParams, threaded branch only. Use two linker NOPs to set
            # Params::min_slice (sp+0x18 + 0x30) after zero initialization.
            # w14 is unused here. Also update the startup log's w3 argument.
            data = bytearray(trial)
            for offset, expected, replacement in (
                (0x1791d34, 0xd503201f, 0x5280000e | min_slice << 5),
                (0x1791d3c, 0xd503201f, 0xb9004bee),
                (0x1791ea4, 0x2a1f03e3, 0x52800003 | min_slice << 5),
            ):
                if data[offset:offset+4] != expected.to_bytes(4, "little"):
                    raise ValueError("unexpected IOP slice initialization")
                data[offset:offset+4] = replacement.to_bytes(4, "little")
            trial = bytes(data)
            if sha256(trial).hexdigest() != SLICE_TRIALS[min_slice]:
                raise ValueError("unexpected IOP slice trial output")
    return trial


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iop4", action="store_true",
                        help="also allow the experimental four-core IOP worker")
    parser.add_argument("--min-slice", type=int, choices=(0, 2048, 8192), default=0)
    parser.add_argument("--event-gap", type=int, choices=(3072, 3840), default=3072)
    parser.add_argument("--omit-reply-stats", action="store_true",
                        help="omit the threaded event monitor for this benchmark only")
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        result = make_trial(args.original.read_bytes(), iop4=args.iop4, min_slice=args.min_slice,
                            omit_reply_stats=args.omit_reply_stats, event_gap=args.event_gap)
        with args.output.open("xb") as out:
            out.write(result)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
