# M11C Switch hardware smoke

## M26 cumulative checkpoint — HARDWARE PENDING

Use `port/switch/Space Rangers HD - A War Apart.nro` from production
`8c092352f262f54231570e2811f08b61f555726a`. It embeds
`build_git=8c09235`, is 7,833,904 bytes and has local SHA-256
`ACAAB6C2FDAB8BCD9CED46F5462CA2FE57971AB8212054576ADB315133A152CB`.
If possible, hash the destination SD file after
copying and require equality; otherwise record `SD SHA = NOT MEASURED`.
Run the exact NRO for at least 45–60 seconds. Save `port.log`, `gr-main.log`
and a 1280×720 screenshot. The screen should show the 50-node release
`Info/PanelM11` fragment at `(298,120)` and the separate real-resource
GraphBuf, scroll controls and Edit diagnostics. The released tab starts
inactive and is activated only for this showcase.

Required log evidence: `build_git=<exact>`, retained `[M23] PASS`,
`[M24] PASS`, `[M25] PASS`, M17 first-cycle PASS, then `[M26] GraphBuf PASS`,
`[M26] ScrollBar PASS`, `[M26] PanelScrollBar PASS`, `[M26] Edit PASS`,
`[M26] real UI PASS` and `[STAGE] M26 GraphBuf/Scroll/Edit/real UI PASS`.
Check the fixed GraphBuf source/scaled, scroll layout, Edit frame, tree and
full-frame fingerprints in the M26 evidence document. Also require
`frames > 0`, `presents > 0`, the M26 memory/perf lines, `exit_reason=plus`,
shutdown PASS and `[BOOT] COMPLETE`. `gr-main.log` should contain only the
normal `Start` line. Hardware status remains pending until these files and
the screenshot have been inspected.
The runtime should also log five `ScrollBar transition position=` values
`1, 51, 101, 151, 200` and advancing Edit caret positions `1, 2, 3`.

## M25 cumulative checkpoint — HARDWARE PASS

The software-gated source is `e2334a4`; the clean ARM64 NRO is 7,727,408
bytes, SHA-256
`F9D1E7A5C91DFA24433A0BD1AEB69009BD393CD864EE21C4FB177701D46989CC`,
with embedded `build_git=e2334a4`. CI run `37851721838` passed. The supplied
physical `port.log` also reports `e2334a4`. M23 and M24 fixed fingerprints
match; M25 reports GraphButton normal/hover/down/hit and Window border MATCH,
raw GI MATCH, GAI frames 0/1 MATCH, and real UI tree/frame
`73a25b4c/26d6a269e96b959b` and `9cec8dc2/39c2ccfd0deb5fbb`.
During the live UI loop, GAI advances `0->4`; M17 cycle
`5b7bc7e9/f70813ac799a25b3` passes. The loop presents 1,303 frames in
61,059 ms, exits through `PLUS`, passes M23/M24/M25 stages and all shutdown
stages, and reaches `[BOOT] COMPLETE`. No FAIL marker occurs. The supplied
`gr-main.log` contains only `Start` and CRLF. The supplied log SHA-256 hashes
are `4FC3F32C99ECE92AEDE1D05DDA0C55853BEAD9FD1F975993B702BD32A7619BC1`
(`port.log`) and
`8B1E909395FA237DD09D038F5A27F6B43E381F29AB50ACD2653B2DE9411EC88D`
(`gr-main.log`). The source NRO's size and local
SHA-256 were remeasured; the SD destination SHA-256 is **NOT MEASURED**.
Runtime fingerprints and the matching embedded/Switch build ID provide the
documented fallback provenance. The supplied 1280×720 Switch screenshot
visibly shows the real `PLBar` subtree near the bottom centre and a separate
GAI element to its right. Its SHA-256 is
`B8442D729F7C2738936805E553ECBF83471881E445AE89DE6B0C2058795E615B`
(53,674-byte JPEG at
`D:/Castlevania__Belmont's_Curse_Demo_20261009_045246_00.jpg`). The filename
is capture metadata, not a game identity claim. The screenshot supplements
the log/hash gate. **M23, M24 and M25 are COMPLETE / HARDWARE PASS.**

After terminal M25 CI and a clean ARM64 build, record the NRO's local path,
size, SHA-256, embedded `build_git` and timestamp before deployment. The
deployment helper verifies source and SD destination SHA-256 when the SD
filesystem is accessible. If destination hashing is unavailable, mark it
`NOT MEASURED` and retain the local hash, build ID and runtime fingerprints.
For deployment with `tools/deploy-switch.ps1`, pass the exact embedded
`-BuildGit <commit>` value; `runtime/deployment.txt` records both source and
destination hashes with the UTC timestamp. The helper checks those hashes
immediately after copying the NRO.

The Switch run must retain exact M23/M24 fixed checkpoints, match the M25 raw
GI, real GraphButton/Window, GAI and real-subtree oracles, show a
`[M25] GAI runtime advance=...` line from the live UI update loop, then report
positive frames/presents, `PLUS` exit and `[BOOT] COMPLETE`.
The supplied screenshot is required visual evidence of the selected subtree.
A local 321×37 subtree hash alone does not demonstrate its appearance on the
Switch screen.

## Deploy

Use the deployment helper rather than manually copying individual release
files. The first command validates the known release baseline and copies the
complete original game once; later commands replace only the NRO.

```powershell
# Первый раз
.\tools\deploy-switch.ps1 -SdRoot 'E:\' -NroPath .\port\switch\Space Rangers HD - A War Apart.nro -GameSource 'D:\Games\Space Rangers HD A War Apart' -InitialGameCopy

# Все следующие сборки
.\tools\deploy-switch.ps1 -SdRoot 'E:\' -NroPath .\port\switch\Space Rangers HD - A War Apart.nro -UpdateOnly
```

Pass the SD filesystem root (for example `E:\`) as `SdRoot`; nested folders are
intentionally rejected. The preflight must end with `READY FOR SWITCH LAUNCH`.
It requires the checked `Rangers.exe`, all M9 release files, equal NRO
source/destination SHA-256 and all writable directories. A failure is a
deployment blocker, not a reason to modify runtime code.

## First launch evidence

After launch, collect logs without touching SD content:

```powershell
.\tools\deploy-switch.ps1 -SdRoot 'E:\' -CollectLogs
```

`CollectLogs` is only a PASS when it copies at least one recognized log; missing
app root, `logs/`, or all logs is a nonzero failure. Inspect `[BOOT]`, `[M9]`,
`[M11] GlobalCache PASS`, `[M11] resource`, `[M8]`, package baseline and
`[BOOT] COMPLETE`. Hardware observations remain separate from host and
cross-build evidence.

The local `tests/test_deploy_switch.ps1` deployment regression passed. After a
successful preflight, the NRO is ready for the first Switch launch.

## M12 Switch runtime test

The M12 NRO must remain visible after startup. Confirm that the heartbeat changes, wait at least 15 seconds, then press `PLUS`. `port.log` must show `runtime ready`, `entering persistent loop`, `exit_reason=plus`, a nonzero frame/present summary, orderly shutdown and `[BOOT] COMPLETE`. Do not treat hbmenu Home handling as the M12 exit test.

## Recorded M12 result

**PASS** - build `63e1f5f`, 1,574 frames/presents over 78,817 ms, `PLUS` exit and `[BOOT] COMPLETE`.

## Recorded M14P hardware result

**PASS** - tested commit and embedded `build_git` `46330b4`. The real GI key `Bm.Captain.2BlazerBi` (`data\\Captain\\2BlazerB.gi`) decoded as Format 0 RGB565 to a 93x104 BGRA CPU image with pitch 372, CRC32 `cf5b1d56`, and FNV-1a `a668e341bc42a6fb`. M13 metadata passed, then the M12 loop ran for 1,506 frames/presents over 73,472 ms, exited through `PLUS`, and reached `[BOOT] COMPLETE`.

The tested `Space Rangers HD - A War Apart.nro` was 7,158,064 bytes with SHA-256 `1CDFFC96A8505BA6D9114222F46CF32B4A16E80C93C93735D13198293E61D97E`. `port.log` confirms embedded `build_git`; the deploy preflight/manifest confirms the NRO SHA-256.

## Recorded M15 hardware result

**PASS** — tested commit and embedded `build_git` `9d8d8bb`; NRO SHA-256 `EC4B1936E2CC7C0E39EBB9DF20FCD60979168BD05D283DDF3C91C5437C695D01`. After M14P, the fixed raw frame 0 of `DATA/BGObj/bg00.gai` passed container validation, GI extraction and Format-0 RGB565 CPU decode. Its GAI CRC32/FNV-1a is `9e05776f`/`03f332f6307d4031`, GI CRC32/FNV-1a `05d665d2`/`3ccdac34b2d0a2cc`, and decoded 2000x2000 BGRA CRC32/FNV-1a `3fc81562`/`ad9d67c6c7ad85b9`. The diagnostic then entered M12, presented 2,003 frames over 100,264 ms, exited through `PLUS`, shut down cleanly and reached `[BOOT] COMPLETE`.

## M15 first hardware attempt

**NOT PASS.** NRO `73bc577` reached `DecodeGaiFormat0Frame` for the fixed real frame and logged matching GAI, GI and pixel CRC32 values, but emitted `[STAGE] M15 GAI FAIL unknown`. The reported FNV-1a values revealed a truncated offset-basis literal in the runtime, whereas the independent release oracle uses the standard 64-bit value. The NRO must be replaced with the correction and retested; this run is not evidence for M15 PASS.

## M16 Switch test

**PASS.** The tested `Space Rangers HD - A War Apart.nro` SHA-256 is `470246273738C66777672E0D88A3449DA3FF47398AC08C16BB3175B5CAE8E08E`, with `build_git=50b778c`. The log records `[STAGE] M16 GI format2 PASS`, all 100 frames, frame 0 CRC32/FNV `83f66519`/`eb000366ca288b23` and aggregate CRC32/FNV `9e4059ce`/`a028ffbf04472afa`. M12 then ran 943 frames/presents for 47,272 ms, exited with `PLUS`, and reached `[BOOT] COMPLETE`.

## Recorded M17 Switch result

**PASS.** The tested NRO was 7,194,928 bytes with SHA-256 `E753BFEAA6BF71C48086C98BB8A27307A0929ECB05B362D343CFA7B8777DCD0D` and embedded `build_git=13ad513`. `DATA/Asteroid/00.gai`, sequence 0, reported 100 positions with 50 ms delays, a 5000 ms nominal cycle, and matching sequence CRC32/FNV-1a `4b1c6ebf`/`47cdc8c73fc1ce61`. The first decoded cycle matched CRC32/FNV-1a `5b7bc7e9`/`f70813ac799a25b3`; its actual duration was 5033 ms, max tick gap 129 ms, and measured tolerance 134 ms. After `[STAGE] M17 GAI playback PASS`, M12 ran 832 frames/presents for 41,746 ms, exited through `PLUS`, and reached `[BOOT] COMPLETE`.

For a re-test, deploy a hash-verified NRO with `-UpdateOnly`, wait at least 15 seconds without pressing `PLUS`, then collect both logs after `PLUS`. A valid run must still contain the M17 fingerprints, `[M17] PASS sequence=0 cycle=1`, `[STAGE] M17 GAI playback PASS`, nonzero frames/presents and `[BOOT] COMPLETE`.

## Recorded M18 Switch result

**PASS.** The tested 7,199,024-byte NRO had SHA-256 `D2322AB4881796FFE3EB55CF493A6191A54547B636EBA10C24EC3FBF91BE9DDB` and embedded `build_git=f9833a5`. `port.log` records `DATA/Asteroid/00.gai`, sequence 0 / source frame 0, decoded 33x40 BGRA with pitch 132 and CRC32/FNV `83f66519`/`eb000366ca288b23`, then centred destination 623,340 in the 1280x720 RGB565 framebuffer and `[M18] compositor PASS`. The supplied Switch screenshot shows the real Asteroid visibly composited over the moving M12 heartbeat. M17 still matched its cycle CRC/FNV `5b7bc7e9`/`f70813ac799a25b3`; its first cycle took 5042 ms with max tick gap 140 ms and tolerance 145 ms. M12 ran 3,331 frames/presents for 166,725 ms, exited through `PLUS`, and reached `[BOOT] COMPLETE`.

## M19 Switch test

Deploy only the NRO whose `port.log` reports the new committed `build_git`; an old `f9833a5` log is M18 evidence only. Leave the scene visible for at least 10 seconds, then press `PLUS` and collect both logs. A M19 PASS requires `[M19] scene compositor BEGIN`, exactly three logged sprites (Asteroid, deterministic second GAI and alpha overlay), `scene_crc32`/`scene_fnv64`, `[M19] scene PASS`, retained M17 cycle evidence, nonzero frames and presents, `exit_reason=plus`, and `[BOOT] COMPLETE`. Capture a screenshot where more than one real resource is visible.

## Recorded M19 Switch result

**HARDWARE PASS.** The tested NRO was 7,219,504 bytes, SHA-256 `E05B83F0675548D25911AC497541EDFF1C8D0EE66CD5FD26922FA9D57EE131FF`, embedded `build_git=3b337cd`. It logged `sprites=3`: Asteroid frame 0 at 583,340 (layer 0), lexical second resource `DATA/Asteroid/01.gai` frame 0 at 664,347 (layer 10), and the 50%-alpha Asteroid overlay at 593,350 (layer 20). The canonical scene fingerprint is CRC32 `ba977214`, FNV64 `240b58539a257627`, canonical bytes 14,244. The supplied screenshot visibly shows both real resources. M19 reported PASS; M17 retained its matching 5,040 ms cycle, and M12 ran 594 frames/presents for 29,993 ms before `PLUS` and `[BOOT] COMPLETE`. The independent Python oracle against the local release tree selected the same sprites and exactly matched this scene fingerprint. CI `37745110922` passed the M19 regression and symbol audit, completing the M19 gates.

## M20 Switch test

Deploy only the committed M20 NRO whose startup log reports its new `build_git`. Keep the three objects visible for 30–60 seconds, then press `PLUS`; do not use a screenshot or an old M19 log as proof. A valid M20 result requires `[M20] GI object BEGIN`, `objects=3`, three object lines with resource/frame/position/layer, `scene_crc32`/`scene_fnv64`, `[M20] GI object PASS`, retained M17 cycle evidence, nonzero M12 frames/presents, `exit_reason=plus` and `[BOOT] COMPLETE`. A screenshot of multiple real resources and the alpha overlay is useful visual evidence but is not a gate when the complete log is supplied.

**HARDWARE PASS.** The tested NRO embedded `build_git=73340fc` and SHA-256 `0F7B909287B28B4D6DD7CE3617DF73E869907ED9F328F9E6A71AF81970523243`. It logged `DATA/Asteroid/00.gai`, `01.gai`, and a 50%-alpha `02.gai` overlay at layers 0/10/20; scene CRC32/FNV64 was `462de41f`/`694d6066b47b99a5`. M20 and the retained M17 cycle passed; M12 produced 3,824 frames/presents in 172,463 ms, exited through `PLUS`, and reached `[BOOT] COMPLETE`. CI `37753205358` passed the M20 regression and symbol audit.

## Recorded M21 Switch result

**HARDWARE PASS.** The one final NRO was 7,547,184 bytes, SHA-256
`6D387610DAD7DA57C1D9F21F00ABF84C67F9AA266421CF54C98567656C8FA3F1`, with
embedded `build_git=fc8adfc`. It logged the deterministic real Simple
`DATA/Planet/Spu00.png` at 128×60, source CRC/FNV `a3721a9c`/
`32ebfdd05d7fa674` and decoded RGB565 CRC/FNV `51e16db2`/
`ffeaf550d3c28655`. The release inventory honestly reported Trans and Alpha
as `NOT_PRESENT`; no arbitrary resource was substituted.

The integrated M20/M21 RGB565 checkpoint matched the independent oracle:
actual and expected CRC32 `4f915772`, FNV64 `52449ae8f8f56c6c`, 1,843,200
bytes. M20 GIObject and M21 both passed; retained M17 completed sequence 0 in
5,008 ms. The persistent loop produced 3,824 frames/presents over 172,747 ms,
then `PLUS` caused a clean shutdown and `[BOOT] COMPLETE`. `gr-main.log`
contains only its expected `Start` marker. The screenshot is supplementary
visual evidence, not a required hardware criterion. CI `37770073920` had
already passed before this one physical test.

## Recorded M22 Switch result

**HARDWARE PASS.** The sole test used the 7,559,472-byte NRO with SHA-256
`ED08444B2B41056C214D8A809E4FA2A5B72C31E372844119191D68863FCC3716` and
embedded `build_git=de807a7`. It reported 10 nodes (4 panels, 3 image leaves,
3 GI leaves), max depth 3, tree CRC32/FNV64 `caab2979`/`0e5557af167f16ec`
(691 bytes), and first-frame CRC32/FNV64 `4f915772`/`52449ae8f8f56c6c`
(1,843,200 bytes). The depth/clip/scroll/active oracle checks all passed.
M17's first cycle took 5,039 ms; M12 presented 2,277 frames over 111,702 ms,
then `PLUS` produced a clean shutdown and `[BOOT] COMPLETE`. `gr-main.log`
contains only its expected `Start` marker. Screenshot evidence is not required.

## Recorded cumulative M23/M24 Switch result

**HARDWARE PASS.** The user manually transferred the cumulative M24 NRO and
supplied physical Switch `port.log` and `gr-main.log`. The local source NRO is
7,698,736 bytes, SHA-256
`93E7A6AA4B4EE71A9C1F6AE93F72B75F63E193152D61F944E4DA2947187B3C89`;
`port.log` confirms embedded `build_git=00808c1` and the expected release
baseline. The SD destination file was not independently rehashed after manual
transfer.

M23 matched the real Russian font source `93df743f`/`4c320b6bc6048343`,
AFT structure `7ecfe087`/`1a1527c347b838c2`, UTF-16 localized text
`b64f251b`/`780519c70238915f`, fixed tree
`ef3ef436`/`6022c76fb3cb9306`, and RGB565 frame
`b36cfe2f`/`6b916c3b29d2a194`. The standalone M23 RC with
`build_git=19eb6a5` remains historical and was not run on Switch.

M24 matched Window layout `80b94d87`/`77ccd5f317a573d6`, Circle Zone hits
`8ae2e69e`/`d34c2faf3f348e0f`, tree
`6f65eea5`/`11b73bf4b18ab6fb`, GraphButton state
`6bff73cb`/`e1747b752476d6d6`, and RGB565 frame
`015d1589`/`5523d509a3a9384d`. `[M23] PASS` and `[M24] PASS` preceded the
dynamic loop. M17 completed one cycle in 5,036 ms; M12 produced 1,322 frames
and presents over 66,151 ms, exited through `PLUS`, then logged dynamic M23
and M24 stage PASS, all shutdown PASS lines, and `[BOOT] COMPLETE`.
`gr-main.log` contains only its expected `Start` marker. M23 and M24 are
**COMPLETE / HARDWARE PASS**.
## M26/M27 cumulative Switch attempt, 2026-10-09

The supplied `G:\port.log` identifies `build_git=f373d33` and matches the local NRO SHA-256 `5CAC745971CAFD9F69CBDB664CDB1914005BEB8B6E583CFDF242DB9A536BD845`. It reaches `[M26] Edit focused frame=0c547e1b/18432c76a6d566c5`, then ends without an M26 PASS, M27 marker, orderly shutdown or `[BOOT] COMPLETE`. `G:\gr-main.log` contains only `Start`; the console displayed the generic program-closed error without a code. This is a physical startup failure in the M26 checkpoint, before M27 interaction proof.

Follow-up commit `ab6a369` removes deep copying of the selected ScrollBar and PanelScrollBar configuration blocks and adds log checkpoints after Edit reset and each control load. The real-release M26 ScrollBar regression and M27 real-input regression pass on the host; ARM64 builds. The precise crash cause and hardware fix remain unconfirmed until the updated NRO runs on Switch.

The second supplied run, `G:\port.log` at 2026-10-09 07:45 UTC, identifies `build_git=5289cde` and its `G:\` NRO SHA-256 matches the local `6CACF525E58604A93BD20C96CE7679F99E56654E821738E7BDFE84427C017625`. It reaches `[M26] PanelScrollBar loaded` after the Edit reset and ScrollBar load, then ends without a failure message or GraphBuf checkpoint. This rules out the removed config copies as a complete fix. The next diagnostic NRO adds markers around control lookup, range/layout validation, GraphBuf creation and decoding to locate the remaining failure.

The supplied `G:\crash_reports.zip` contains matching Atmosphère hbloader reports at 06:53:54 and 07:45:48 UTC. Both report `Data Abort`, fault address `0x2c`, in `okgf_set_math_precision` called by `GraphBufferCpu::Rescale` while preparing M26 GraphBuf. The Switch OKGF static library used C11 `_Thread_local` math state, whose TLS base was null in this hbloader context. The Switch-only OKGF build now removes C11 TLS storage for its main-thread math state; host OKGF builds and upstream sources are unchanged. The following physical run confirmed that this crash was eliminated.

The physical `build_git=241efc4` run confirms startup proceeds past GraphBuf and enters the persistent loop. Two supplied logs reach M27 ScrollBar position 53, then report `scroll-moved` frame `c460a53e/c68235dbfa5624b5` and exit through the M27 strict frame-failure path with orderly shutdown and `[BOOT] COMPLETE`. The host-only scroll frame `50d0d772/230a5072582bdb54` omitted the runtime GraphBuf and used the control's original test position. A new release-backed host composite check exactly matches the Switch frame. Because the failed gate stopped the script before `[M27] LIVE INPUT READY`, these runs do not demonstrate live manual input.

The next supplied `G:\port.log` reports `build_git=f9c98de` and the corrected `scroll-moved` frame. Scripted M27 interaction passed, `[M27] LIVE INPUT READY` appeared, and 16 live A down/up pairs were logged as the cursor moved. The user reports moving the white crosshair and pressing UI elements. PLUS ended the loop after 40,744 ms with 633 frames/presents; M17 through M27 runtime stages, shutdown and `[BOOT] COMPLETE` passed. `G:\gr-main.log` contains only `Start`. This confirms live pointer/A input and the OKGF startup fix on hardware. No B/right-click event was logged, X/Y are unbound in M27, the SD destination SHA-256 was not measured, and the documented 45–60 s run plus screenshot remain open. Status: **HARDWARE PARTIAL / FINAL SMOKE PENDING**.

A second `f9c98de` run supplied a 1280×720 screenshot of the real UI and white cursor. After live input readiness, `G:\port.log` logged five B/right-down/up pairs and three A/left-down/up pairs. The scripted M27 interaction, retained M17–M27 stages, orderly shutdown and `[BOOT] COMPLETE` passed. PLUS ended 349 frames/presents after 24,150 ms; `G:\gr-main.log` again contains only `Start`. Physical B dispatch and visual output are confirmed. Neither this continuous run nor the preceding 40,744 ms run met the specified 45–60 s duration; the SD destination SHA-256 was not measured. Status: **HARDWARE PARTIAL / FINAL DURATION PENDING**.

The final supplied `f9c98de` `G:\port.log` ran 116,707 ms and presented 1,960 frames. It recorded four A/left and six B/right down/up pairs after live input became ready. M17 cycle, scripted M27 interaction, all retained M17–M27 stages, shutdown and `[BOOT] COMPLETE` passed; PLUS ended the loop normally. `G:\gr-main.log` contains only `Start`. This sustained run exceeds the requested 45–60 s observation interval, and the prior same-build screenshot supplies visual evidence. The local NRO SHA-256 is `99F9B88B8FCD224B7D1F10FD35FB24AF67DA359571C0B880EF09D60E8734A098`; the SD destination SHA-256 was not measured. Status: **M26/M27 COMPLETE / HARDWARE PASS**.

For the next run, copy the latest cumulative `port/switch/Space Rangers HD - A War Apart.nro` from `codex/m27-input-focus`, check its local SHA-256 against the SD destination if possible, and require its embedded `build_git` in the new `port.log`. The [M27 interaction procedure](archive/milestones/milestone27-input-focus-events.md#switch-smoke-when-hardware-is-available) applies only after the log records the retained M26 PASS stage. M27 then requires scripted event `004504e6/1192cd139f06a4a0`, initial/hover/down frames `cb1a12b3/fbca196e86b2f452`, `fb83833b/5c7d41d26204f9cd`, `12dd6ab5/ffe66f7b03cca7cd`, `[M27] LIVE INPUT READY`, PLUS exit, shutdown PASS and `[BOOT] COMPLETE`.
