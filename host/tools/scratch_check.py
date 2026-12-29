#!/usr/bin/env -S uv run --with vulkan python3
"""Compile fragment shaders for a Radeon RX 6800, print how long each is, and fail if one keeps data in scratch memory.

A shader with scratch memory draws the right picture, but slowly. A driver may copy a constant array to memory for every
pixel because a loop reads it, and one harmless edit can start that. Neither the source nor the SPIR-V shows it. A table in a
storage buffer (Gpu.tables) cannot do this.

Only Mesa's Radeon driver tells, so this runs on Linux. The driver compiles for a card that is not there, so any computer
with that driver will do. Inputs, outputs and descriptors are read from the modules. Tell it the outputs' formats and the
samples, because the driver compiles for those too.
"""
# Python, because the `vulkan` wheel calls the driver without a binding of our own.
import argparse
import os
import struct
import sys
from pathlib import Path

CARD = "navi21"
FLOAT, SIGNED, UNSIGNED = "SFLOAT", "SINT", "UINT"


class Module:
    """What a pipeline must know of one SPIR-V module: its vertex inputs, its outputs and its descriptors."""

    def __init__(self, path):
        self.path, self.code = path, Path(path).read_bytes()
        if self.code[:4] != b"\x03\x02\x23\x07" or len(self.code) % 4:
            raise SystemExit(f"{path} is not SPIR-V")
        words = struct.unpack(f"<{len(self.code) // 4}I", self.code)
        self.types, self.marks, self.variables, at = {}, {}, [], 5
        while at < len(words):
            size, code = words[at] >> 16, words[at] & 0xffff
            if not size:
                raise SystemExit(f"{path} is not SPIR-V")
            rest = words[at + 1:at + size]
            if code == 71:                                  # OpDecorate
                self.marks.setdefault(rest[0], {})[rest[1]] = rest[2] if len(rest) > 2 else True
            elif code == 59:                                # OpVariable: its type, its name and where it lives
                self.variables.append(rest[:3])
            elif 19 <= code <= 32:                          # OpTypeVoid to OpTypePointer, by name
                self.types[rest[0]] = (code, rest[1:])
            at += size

    def located(self, storage):
        """{location: (kind of number, how many)} of the inputs or outputs."""
        found = {}
        for pointer, name, where in self.variables:
            place = self.marks.get(name, {}).get(30)        # Location
            if where != storage or place is None:
                continue
            code, rest = self.types[self.types[pointer][1][1]]
            many = 1
            if code == 23:                                  # OpTypeVector
                many, (code, rest) = rest[1], self.types[rest[0]]
            if code not in (21, 22) or rest[0] != 32:       # OpTypeInt, OpTypeFloat
                raise SystemExit(f"{self.path}: location {place} is not made of 32-bit numbers")
            found[place] = (FLOAT if code == 22 else SIGNED if rest[1] else UNSIGNED, many)
        return found

    def descriptors(self):
        """{set: {binding: Vulkan's type}}"""
        import vulkan as vk

        found = {}
        for pointer, name, where in self.variables:
            marks = self.marks.get(name, {})
            if 34 not in marks:                             # DescriptorSet
                continue
            inner = self.types[pointer][1][1]
            if where == 0 and self.types[inner][0] == 27:   # UniformConstant, OpTypeSampledImage
                kind = vk.VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
            elif where == 12 or where == 2 and 3 in self.marks.get(inner, {}):      # StorageBuffer, or Uniform with BufferBlock
                kind = vk.VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
            elif where == 2:
                kind = vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
            else:
                raise SystemExit(f"{self.path}: set {marks[34]}, binding {marks[33]} is not a sampler, a uniform block or a storage buffer")
            found.setdefault(marks[34], {})[marks[33]] = kind
        return found


def constant(name):
    import vulkan as vk

    value = getattr(vk, name, None)
    if value is None:
        raise SystemExit(f"Vulkan has no {name}")
    return value


def measure(front, files, colours, samples):
    """Scratch bytes and instructions of each fragment shader, drawn after this vertex shader into these formats."""
    import vulkan as vk

    app = vk.VkApplicationInfo(apiVersion=vk.VK_MAKE_VERSION(1, 2, 0))
    try:
        instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(pApplicationInfo=app), None)
        card = vk.vkEnumeratePhysicalDevices(instance)[0]
    except (vk.VkError, IndexError):
        raise SystemExit("Install Mesa's Radeon driver for Vulkan") from None
    name = vk.vkGetPhysicalDeviceProperties(card).deviceName
    if CARD not in name.lower():
        raise SystemExit(f"Expected Mesa's Radeon driver to stand in for {CARD}, found {name}")
    features = vk.VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR(pipelineExecutableInfo=True)
    queue = vk.VkDeviceQueueCreateInfo(queueFamilyIndex=0, pQueuePriorities=[1.])
    device = vk.vkCreateDevice(card, vk.VkDeviceCreateInfo(
        pNext=features, pQueueCreateInfos=[queue], ppEnabledExtensionNames=["VK_KHR_pipeline_executable_properties"],
        pEnabledFeatures=vk.vkGetPhysicalDeviceFeatures(card)), None)
    executables = vk.vkGetDeviceProcAddr(device, "vkGetPipelineExecutablePropertiesKHR")
    statistics = vk.vkGetDeviceProcAddr(device, "vkGetPipelineExecutableStatisticsKHR")

    samples = constant(f"VK_SAMPLE_COUNT_{samples}_BIT")
    drawn_on, behind_all = vk.VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, vk.VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
    attachment = lambda format, layout: vk.VkAttachmentDescription(
        format=constant(f"VK_FORMAT_{format}"), samples=samples, loadOp=vk.VK_ATTACHMENT_LOAD_OP_CLEAR,
        storeOp=vk.VK_ATTACHMENT_STORE_OP_STORE, stencilLoadOp=vk.VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        stencilStoreOp=vk.VK_ATTACHMENT_STORE_OP_DONT_CARE, finalLayout=layout)
    target = vk.vkCreateRenderPass(device, vk.VkRenderPassCreateInfo(
        pAttachments=[*(attachment(format, drawn_on) for format in colours), attachment("D32_SFLOAT", behind_all)],
        pSubpasses=[vk.VkSubpassDescription(
            pipelineBindPoint=vk.VK_PIPELINE_BIND_POINT_GRAPHICS,
            pColorAttachments=[vk.VkAttachmentReference(attachment=i, layout=drawn_on) for i in range(len(colours))],
            pDepthStencilAttachment=vk.VkAttachmentReference(attachment=len(colours), layout=behind_all))]), None)

    module = lambda code: vk.vkCreateShaderModule(device, vk.VkShaderModuleCreateInfo(codeSize=len(code), pCode=code), None)
    both = vk.VK_SHADER_STAGE_VERTEX_BIT | vk.VK_SHADER_STAGE_FRAGMENT_BIT
    # One buffer holds every vertex input, one after the other.
    lanes, stride = [], 0
    for place, (kind, many) in sorted(front.located(1).items()):
        lanes.append(vk.VkVertexInputAttributeDescription(
            location=place, binding=0, format=constant(f"VK_FORMAT_{'R32G32B32A32'[:3 * many]}_{kind}"), offset=stride))
        stride += 4 * many
    buffers = [vk.VkVertexInputBindingDescription(binding=0, stride=stride, inputRate=vk.VK_VERTEX_INPUT_RATE_VERTEX)] if lanes else []
    # The size of the picture is not in the code.
    side = 256
    area = vk.VkRect2D(offset=vk.VkOffset2D(0, 0), extent=vk.VkExtent2D(side, side))
    for path in files:
        back = Module(path)
        most = max(back.located(3), default=0)
        if most >= len(colours):
            raise SystemExit(f"{path} writes output {most}. Give --color for each output")
        wanted = {}
        for part in (front.descriptors(), back.descriptors()):
            for number, rows in part.items():
                wanted.setdefault(number, {}).update(rows)
        layouts = [vk.vkCreateDescriptorSetLayout(device, vk.VkDescriptorSetLayoutCreateInfo(pBindings=[
            vk.VkDescriptorSetLayoutBinding(binding=b, descriptorType=kind, descriptorCount=1, stageFlags=both)
            for b, kind in sorted(wanted.get(number, {}).items())]), None) for number in range(max(wanted, default=-1) + 1)]
        layout = vk.vkCreatePipelineLayout(device, vk.VkPipelineLayoutCreateInfo(pSetLayouts=layouts), None)
        stages = [vk.VkPipelineShaderStageCreateInfo(stage=stage, module=module(shader.code), pName="main")
                  for stage, shader in ((vk.VK_SHADER_STAGE_VERTEX_BIT, front), (vk.VK_SHADER_STAGE_FRAGMENT_BIT, back))]
        blend = [vk.VkPipelineColorBlendAttachmentState(blendEnable=False, colorWriteMask=15) for _ in colours]
        pipeline = vk.vkCreateGraphicsPipelines(device, None, 1, [vk.VkGraphicsPipelineCreateInfo(
            flags=vk.VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR, pStages=stages,
            pVertexInputState=vk.VkPipelineVertexInputStateCreateInfo(pVertexBindingDescriptions=buffers, pVertexAttributeDescriptions=lanes),
            pInputAssemblyState=vk.VkPipelineInputAssemblyStateCreateInfo(topology=vk.VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST),
            pViewportState=vk.VkPipelineViewportStateCreateInfo(pViewports=[vk.VkViewport(0, 0, side, side, 0, 1)], pScissors=[area]),
            pRasterizationState=vk.VkPipelineRasterizationStateCreateInfo(
                polygonMode=vk.VK_POLYGON_MODE_FILL, cullMode=vk.VK_CULL_MODE_NONE, frontFace=vk.VK_FRONT_FACE_COUNTER_CLOCKWISE, lineWidth=1.),
            pMultisampleState=vk.VkPipelineMultisampleStateCreateInfo(rasterizationSamples=samples),
            pDepthStencilState=vk.VkPipelineDepthStencilStateCreateInfo(
                depthTestEnable=True, depthWriteEnable=True, depthCompareOp=vk.VK_COMPARE_OP_LESS),
            pColorBlendState=vk.VkPipelineColorBlendStateCreateInfo(pAttachments=blend),
            layout=layout, renderPass=target, subpass=0)], None)[0]
        found = {}
        for index, part in enumerate(executables(device, vk.VkPipelineInfoKHR(pipeline=pipeline))):
            if part.stages & vk.VK_SHADER_STAGE_FRAGMENT_BIT:
                for row in statistics(device, vk.VkPipelineExecutableInfoKHR(pipeline=pipeline, executableIndex=index)):
                    found[row.name.lower()] = row.value.u64
        yield path, next(v for k, v in found.items() if k.startswith("scratch")), found["instructions"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--vertex", required=True, metavar="FILE.spv", help="the vertex shader they are drawn after")
    parser.add_argument("--color", action="append", metavar="FORMAT", help="the format of an output as Vulkan names it, such as "
                        "R16G16B16A16_SFLOAT. Once for each output, in order. R8G8B8A8_UNORM alone if left out")
    parser.add_argument("--samples", type=int, default=1, help="samples of a pixel (default 1)")
    parser.add_argument("files", nargs="+", metavar="FRAGMENT.spv")
    args = parser.parse_args()
    if sys.platform != "linux":
        raise SystemExit("Only Mesa's Radeon driver on Linux can answer this")
    if os.environ.get("RADV_FORCE_FAMILY") != CARD:
        # The driver reads this once, when it loads.
        os.environ.update(RADV_FORCE_FAMILY=CARD, MESA_SHADER_CACHE_DISABLE="true", VK_LOADER_DRIVERS_SELECT="*radeon*")
        os.execv(sys.executable, [sys.executable, *sys.argv])
    bad, wide = 0, max(len(Path(path).name) for path in args.files)
    for path, scratch, count in measure(Module(args.vertex), args.files, args.color or ["R8G8B8A8_UNORM"], args.samples):
        bad += scratch > 0
        print(f"{'SCRATCH' if scratch else 'ok':8}{Path(path).name:{wide}} {scratch:7} bytes of scratch, {count} instructions", flush=True)
    if bad:
        raise SystemExit("Move the array a loop reads into a storage buffer, or undo the last edit, until this is 0")


if __name__ == "__main__":
    main()
