"""Vulkan's and Metal's validation messages in a run's output, as problems:
the Khronos layer's text and JSON forms, GPU-assisted validation's place
in a shader, Metal's API validation (an assertion, or logged) and shader
validation; the same message every frame as one row, counted; and Enter
on a VUID's row showing the spec's statement, from a validusage.json.

The samples in tests/validation are real output. Vulkan's: the Khronos
validation layers 1.4.363 (Arch's vulkan-validation-layers 1.4.363.1,
RADV on an RX 7900 XT), from bad.c and gpuav.c there (oob.comp built by
glslangValidator -g), run as each case below says. Metal's: macOS 27.2 on
Apple silicon, from bad.m there. validusage.json is a few entries of
Vulkan-Headers' 1.4.363 file (/usr/share/vulkan/registry on Arch), as
they are there. The one-line form of layers before 1.3.290 is not
installed anywhere here: its case is written from that form's documented
shape (the task's own example of it), not run.
"""

import os
import shutil
import subprocess

VK = (
    "no file | >▸W vkCreateInstance(): Information with the layer settings provided: | E vkCreateBuffer(): pCreateInfo->size is zero. | W vkBindBufferMemory(): Trying to bind VkBuffer 0x20000000002 to a memory block which is fully consumed by the buffer. The required size of the allocation is 256, but smaller buffers like this should be sub-allocated from larger memory blocks. (Current threshold is 1048576 bytes) | ▸E vkCmdSetLineWidth(): lineWidth is 2.000000 (not 1.0), but the wideLines feature was not enabled. ×3 | ▸E vkFreeCommandBuffers(): pCommandBuffers[0] (VkCommandBuffer 0x5580ceb62780[frame commands]) is in use. | E vkDestroyFence(): can't be called on VkFence 0x50000000005 that is currently in use by VkQueue 0x5580ceb82850"
)
GPUAV = (
    "no file | >▸W vkCreateInstance(): Information with the layer settings provided: | ▸W vkCreateDevice(): Warning that validation is adjusting settings: | ▸W vkCreateDevice(): Warning that validation is adjusting settings: | file oob.comp | ▸E 7 vkCmdDispatch(): (set = 0, binding = 0, index 0)  access out of bounds. The descriptor buffer (VkBuffer 0x90000000009) size is 16 bytes, 16 bytes were bound, and the highest out of bounds access was at [259] bytes"
)
ONELINE = r"""echo 'validation layer: Validation Error: [ VUID-vkCmdWaitEvents2-dependencyFlags-10394 ] Object 0: handle = 0x5566778899aa, name = frame commands, type = VK_OBJECT_TYPE_COMMAND_BUFFER; | MessageID = 0x1a2b3c4d | vkCmdWaitEvents2(): pDependencyInfos[0].dependencyFlags includes VK_DEPENDENCY_BY_REGION_BIT. The Vulkan spec states: The dependencyFlags member of any element of pDependencyInfo must not include any of the following bits (https://docs.vulkan.org/spec/latest/chapters/synchronization.html#VUID-vkCmdWaitEvents2-dependencyFlags-10394)'
echo 'validation layer: Validation Error: [ VUID-vkCmdWaitEvents2-dependencyFlags-10394 ] Object 0: handle = 0x5566778899bb, name = frame commands, type = VK_OBJECT_TYPE_COMMAND_BUFFER; | MessageID = 0x1a2b3c4d | vkCmdWaitEvents2(): pDependencyInfos[0].dependencyFlags includes VK_DEPENDENCY_BY_REGION_BIT. The Vulkan spec states: The dependencyFlags member of any element of pDependencyInfo must not include any of the following bits (https://docs.vulkan.org/spec/latest/chapters/synchronization.html#VUID-vkCmdWaitEvents2-dependencyFlags-10394)'
exit 1
"""


def setup(t):
    """A folder whose tasks print the samples (the shader beside them, for
    GPU-assisted validation's place)."""
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    S = os.path.join(t.here, "validation")
    t.env["BLIT_VALIDUSAGE"] = os.path.join(S, "validusage.json")
    os.makedirs(t.path("app"))
    shutil.copy(os.path.join(S, "oob.comp"), t.path("app"))
    make = ""
    # VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT VK_LAYER_REPORT_FLAGS=error:warn:perf:info ./bad
    make += "text:\n\t@cat %s/vk-text.txt\n" % S
    # The same, with VK_LAYER_MESSAGE_FORMAT_JSON=1.
    make += "json:\n\t@cat %s/vk-json.txt\n" % S
    # VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_GPUAV_ENABLE=1 ./gpuav (and with VK_LAYER_MESSAGE_FORMAT_JSON=1)
    make += "gpuav:\n\t@cat %s/vk-gpuav.txt\n" % S
    make += "gpuavjson:\n\t@cat %s/vk-gpuav-json.txt\n" % S
    # MTL_DEBUG_LAYER=1 ./bad api; MTL_DEBUG_LAYER=1 MTL_DEBUG_LAYER_ERROR_MODE=nslog ./bad api 3;
    # MTL_SHADER_VALIDATION=1 MTL_SHADER_VALIDATION_REPORT_TO_STDERR=1 ./bad shader
    make += "assert:\n\t@cat %s/mtl-assert.txt\n" % S
    make += "nslog:\n\t@cat %s/mtl-nslog.txt\n" % S
    make += "shader:\n\t@cat %s/mtl-shader.txt\n" % S
    # The text form's first messages, then (once the test has made the file
    # go, after it saw their rows taken) the rest: the repeats of one after
    # its row was taken from the terminal.
    make += "slow:\n\t@head -32 %s/vk-text.txt\n\t@while [ ! -e go ]; do sleep 0.01; done\n\t@tail -n +33 %s/vk-text.txt\n" % (S, S)
    make += "oneline:\n\t@sh oneline.sh\n"
    t.write("app/Makefile", make)
    # Before 1.3.290 (written from the documented shape: see above), each on a
    # line of its own, a messenger's words before it; with an object's name.
    t.write("app/oneline.sh", ONELINE)
    return t.path("app"), S


def tidy(t, line):
    return line.replace(t.here, "@").replace(t.dir, "~")


def run(t, script, n=1, env=None):
    """The last n lines the run printed, joined by /."""
    out = t.once("workdir:%s;frame;%s" % (t.path("app"), script), size="1000x700", env=env)
    return "/".join(tidy(t, l) for l in out[-n:])


def test_vulkan(t):
    F, S = setup(t)
    t.check(
        "the layer's text: a row each, no place, the Information left out, the line width every frame one row (x3)",
        run(t, "buildrun:make text;buildwait;problemsdump"),
        "button: ▶ make text · 4 errors | make text 6 · done | " + VK,
    )
    vkjson = VK.replace("0x5580ceb62780", "0x55c221b69fe0", 1).replace("0x5580ceb82850", "0x55c221b48eb0", 1)
    t.check("its JSON: the same rows", run(t, "buildrun:make json;buildwait;problemsdump"), "button: ▶ make json · 4 errors | make json 6 · done | " + vkjson)
    # (The first part's rows waited for, the line width's with its notes;
    # then the rest let go.)
    b = t.blit(size="1000x700")
    first = b("workdir:%s;frame;buildrun:make slow;problemswait:▸E vkCmdSetLineWidth(): lineWidth is 2.000000 (not 1.0), but the wideLines feature was not enabled.;problemsdump" % F)
    t.write("app/go", "")
    rest = b("buildwait;problemsdump")
    got = tidy(t, first[-1] if first else "") + "/" + tidy(t, rest[-1] if rest else "")
    t.check(
        "said again after its row was taken: the row counts it",
        got,
        "button: ■ Stop · 2 errors | make slow 4 · running… | no file | >▸W vkCreateInstance(): Information with the layer settings provided: | E vkCreateBuffer(): pCreateInfo->size is zero. | W vkBindBufferMemory(): Trying to bind VkBuffer 0x20000000002 to a memory block which is fully consumed by the buffer. The required size of the allocation is 256, but smaller buffers like this should be sub-allocated from larger memory blocks. (Current threshold is 1048576 bytes) | ▸E vkCmdSetLineWidth(): lineWidth is 2.000000 (not 1.0), but the wideLines feature was not enabled./button: ▶ make slow · 4 errors | make slow 6 · done | "
        + VK,
    )
    t.check(
        "GPU-assisted validation: at the shader's own line (the warnings, which say what they are about on the lines under them, a row each)",
        run(t, "buildrun:make gpuav;buildwait;problemsdump"),
        "button: ▶ make gpuav · 1 error | make gpuav 4 · done | " + GPUAV,
    )
    t.check("and in JSON", run(t, "buildrun:make gpuavjson;buildwait;problemsdump"), "button: ▶ make gpuavjson · 1 error | make gpuavjson 4 · done | " + GPUAV)
    t.check("Enter on it: its line in the shader", run(t, "buildrun:make gpuav;buildwait;key:cmd+shift+m;key:Down;key:Down;key:Down;key:Return;docdump:0"), "> |    data.v[i] = 7;")


def test_the_specs_statement(t):
    # Enter on a VUID's row (and the command for the one picked): the spec's
    # statement, in a tab.
    F, S = setup(t)
    t.check(
        "Enter: the spec's statement of its VUID",
        run(t, "buildrun:make text;buildwait;key:cmd+shift+m;key:Down;key:Return;vuwait;docdump:8", 7),
        "VUID-VkBufferCreateInfo-size-00912/> |VUID-VkBufferCreateInfo-size-00912/  VkBufferCreateInfo/  /  size must be greater than 0/  /  Vulkan 1.4.363, @/validation/validusage.json",
    )
    t.check(
        "the command: the picked one's",
        run(t, "buildrun:make text;buildwait;key:cmd+shift+m;key:Down;key:Down;key:Down;key:Escape;command:Show the Vulkan spec's statement of the picked problem's VUID;vuwait;docdump:8", 7),
        "VUID-vkCmdSetLineWidth-lineWidth-00788/> |VUID-vkCmdSetLineWidth-lineWidth-00788/  vkCmdSetLineWidth/  /  If the wideLines feature is not enabled, lineWidth must be 1.0/  /  Vulkan 1.4.363, @/validation/validusage.json",
    )
    t.check(
        "one with no VUID: none",
        run(t, "buildrun:make text;buildwait;key:cmd+shift+m;key:Return;command:Show the Vulkan spec's statement of the picked problem's VUID"),
        "blit: The problem picked names no VUID",
    )
    t.check(
        "the one-line form: the message after its MessageID, up to the statement; the second (another handle) counted",
        run(t, "buildrun:make oneline;buildwait;problemsdump"),
        "button: ▶ make oneline · 1 error | make oneline 1 · failed (exit 2) | no file | >▸E vkCmdWaitEvents2(): pDependencyInfos[0].dependencyFlags includes VK_DEPENDENCY_BY_REGION_BIT. ×2",
    )
    t.check(
        "a statement with a list: an item a line",
        run(t, "buildrun:make oneline;buildwait;key:cmd+shift+m;key:Return;vuwait;docdump:12", 12),
        "VUID-vkCmdWaitEvents2-dependencyFlags-10394/> |VUID-vkCmdWaitEvents2-dependencyFlags-10394/  vkCmdWaitEvents2/  /  The dependencyFlags member of any element of pDependencyInfo must not include/  any of the following bits:/    • VK_DEPENDENCY_BY_REGION_BIT/    • VK_DEPENDENCY_DEVICE_GROUP_BIT/    • VK_DEPENDENCY_VIEW_LOCAL_BIT/    • VK_DEPENDENCY_FEEDBACK_LOOP_BIT_EXT/  /  Vulkan 1.4.363, @/validation/validusage.json",
    )
    vu = "buildrun:make text;buildwait;key:cmd+shift+m;key:Down;key:Return;vuwait"
    t.check("no validusage.json: said so", run(t, vu, env={"BLIT_VALIDUSAGE": t.path("none.json")}), "blit: Cannot read ~/none.json")
    with open(os.path.join(S, "validusage.json"), "rb") as f:
        t.write("cut.json", f.read(300))
    t.check("one with no entries: said so", run(t, vu, env={"BLIT_VALIDUSAGE": t.path("cut.json")}), "blit: ~/cut.json has no valid usage in it")
    t.check(
        "a VUID it does not have (the few here have not vkDestroyFence's): said so",
        run(t, "buildrun:make json;buildwait;key:cmd+shift+m;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;vuwait", env={"BLIT_VALIDUSAGE": os.path.join(S, "validusage.json")}),
        "blit: VUID-vkDestroyFence-fence-01120 is not in @/validation/validusage.json (Vulkan 1.4.363)",
    )


def test_fetched(t):
    # None on the system: Vulkan-Headers' fetched (BLIT_VALIDUSAGE_URL names
    # the file here) into blit's data folder (the test's own); where it cannot
    # be had, why: curl's own words, or that there is no curl (the shell keeps
    # the PATH it is given, which has none). (Where the system has a
    # validusage.json, nothing is fetched: skipped.)
    for f in ("/usr/share", "/usr/local/share", "/opt/homebrew/share"):
        if os.path.exists(f + "/vulkan/registry/validusage.json"):
            t.skip("this machine has %s/vulkan/registry/validusage.json: nothing is fetched" % f)
    F, S = setup(t)
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" curl', "sh", t.here, bare], check=True)
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    vu = "buildrun:make text;buildwait;key:cmd+shift+m;key:Down;key:Return;vuwait"
    # (zsh's, where there is one: it takes a bare =word for a program's path.)
    login = shutil.which("zsh") or os.environ.get("SHELL") or "/bin/sh"
    got = run(t, vu, env={"BLIT_VALIDUSAGE": None, "VULKAN_SDK": None, "SHELL": login, "XDG_DATA_HOME": t.path("data1"), "BLIT_VALIDUSAGE_URL": t.path("no-such.json")})
    got = got.replace("Could not open file", "Couldn't open file")  # (curl's own words: the Mac's 8.7 says "Couldn't", Arch's 8.23 "Could not")
    t.check("none here, and the fetch failed: curl's words", got, "blit: No validusage.json here, and fetching Vulkan-Headers' failed: curl: (37) Couldn't open file ~/no-such.json")
    got = run(t, vu, env={"BLIT_VALIDUSAGE": None, "VULKAN_SDK": None, "XDG_DATA_HOME": t.path("data2"), "SHELL": plainsh, "PATH": bare})
    t.check("none here, and no curl to fetch it with: said", got, "blit: No validusage.json here, and fetching Vulkan-Headers' failed: curl is not installed on %s" % t.machine)
    got = run(t, vu + ";docdump:8", env={"BLIT_VALIDUSAGE": None, "VULKAN_SDK": None, "XDG_DATA_HOME": t.path("data3"), "BLIT_VALIDUSAGE_URL": os.path.join(S, "validusage.json")})
    t.check("fetched: read from blit's copy", got, "  Vulkan 1.4.363, ~/data3/blit/vulkan/validusage-v1.4.363.json")


def test_metal(t):
    F, S = setup(t)
    t.check(
        "Metal's assertion",
        run(t, "buildrun:make assert;buildwait;problemsdump"),
        "button: ▶ make assert · 1 error | make assert 1 · done | no file | >E Draw Errors Validation: missing vertexDescriptor Buffer binding at index 0.",
    )
    t.check(
        "logged, frame after frame: each thing wrong a row, counted",
        run(t, "buildrun:make nslog;buildwait;problemsdump"),
        "button: ▶ make nslog · 2 errors | make nslog 2 · done | no file | >E Draw Errors Validation: missing vertexDescriptor Buffer binding at index 0. ×3 | E Draw Errors Validation: Vertex Function(vmain): missing Buffer binding at index 0 for vertexBuffer.0[0]. ×3",
    )
    t.check(
        "shader validation: at its GPU stack's first frame (a library made at run time: program_source)",
        run(t, "buildrun:make shader;buildwait;problemsdump"),
        "button: ▶ make shader · 1 error | make shader 1 · done | file /program_source | >▸E 7:19 Invalid store in 'device' or 'constant' address space at offset 16384, executing compute function: \"fill\"",
    )
    t.check("its row has no statement to show", run(t, "buildrun:make assert;buildwait;key:cmd+shift+m;key:Return;command:Show the Vulkan spec's statement of the picked problem's VUID"), "blit: The problem picked names no VUID")
