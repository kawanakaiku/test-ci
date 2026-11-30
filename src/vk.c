/* Vulkan の裏方 (lavapipe・SwiftShader)。1 枚分の命令を 1 つの命令バッファーに記録して、毎枚送る。 */
#define VK_NO_PROTOTYPES
#include "bench.h"
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "spirv.h"

#define FUNCS(X) \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define DFUNCS(X) \
    X(vkGetDeviceQueue) X(vkCreateImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) \
    X(vkBindImageMemory) X(vkCreateImageView) X(vkCreateFramebuffer) X(vkCreateRenderPass) \
    X(vkCreateShaderModule) X(vkCreateGraphicsPipelines) X(vkCreateDescriptorSetLayout) \
    X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) \
    X(vkCreatePipelineLayout) X(vkCreateSampler) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) \
    X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdClearColorImage) \
    X(vkCmdClearDepthStencilImage) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDraw) X(vkCmdSetViewport) X(vkCmdSetScissor) \
    X(vkCmdClearAttachments) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkQueueSubmit) \
    X(vkQueueWaitIdle) X(vkCreateFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateBuffer) \
    X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) X(vkDeviceWaitIdle)
#define DECL(f) static PFN_##f f;
FUNCS(DECL)
DFUNCS(DECL)
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkCreateInstance pvkCreateInstance;

static VkInstance instance;
static VkPhysicalDevice physical;
static VkDevice device;
static VkQueue queue;
static VkRenderPass rp_depth, rp_color;
static VkPipeline pipelines[ST_COUNT];
static VkPipelineLayout layout;
static VkDescriptorSet sets[1 + MAX_TARGETS];
static VkCommandBuffer frame_cmd, util_cmd;
static VkFence fence;
static struct { VkImage image; VkImageView view; VkFramebuffer fb; } targets[MAX_TARGETS];
static VkImage depth_image, sprite_image;
static VkImageView depth_view, sprite_view;
static VkPhysicalDeviceMemoryProperties memprops;

#define VK(call) do { VkResult res_ = (call); if (res_ != VK_SUCCESS) fail("%s = %d", #call, res_); } while (0)

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < memprops.memoryTypeCount; i++)
        if ((bits >> i & 1) && (memprops.memoryTypes[i].propertyFlags & want) == want) return i;
    fail("no memory type %#x", want);
    return 0;
}

static VkDeviceMemory alloc(VkMemoryRequirements req, VkMemoryPropertyFlags want)
{
    VkMemoryAllocateInfo info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    info.allocationSize = req.size;
    info.memoryTypeIndex = memory_type(req.memoryTypeBits, want);
    VkDeviceMemory mem;
    VK(vkAllocateMemory(device, &info, NULL, &mem));
    return mem;
}

static void make_image(int w, int h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                       VkImage *image, VkImageView *view)
{
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = (VkExtent3D){(uint32_t)w, (uint32_t)h, 1};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    VK(vkCreateImage(device, &info, NULL, image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, *image, &req);
    VK(vkBindImageMemory(device, *image, alloc(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0));
    VkImageViewCreateInfo v = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = *image;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = format;
    v.subresourceRange = (VkImageSubresourceRange){aspect, 0, 1, 0, 1};
    VK(vkCreateImageView(device, &v, NULL, view));
}

static VkRenderPass make_render_pass(int depth)
{
    VkAttachmentDescription att[2] = {{0}};
    att[0].format = VK_FORMAT_R8G8B8A8_UNORM;
    att[1].format = VK_FORMAT_D16_UNORM;
    for (int i = 0; i < 2; i++) {
        att[i].samples = VK_SAMPLE_COUNT_1_BIT;
        att[i].loadOp = att[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        att[i].storeOp = att[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        att[i].initialLayout = att[i].finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkAttachmentReference color = {0, VK_IMAGE_LAYOUT_GENERAL}, ds = {1, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription sub = {0};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &color;
    if (depth) sub.pDepthStencilAttachment = &ds;
    VkRenderPassCreateInfo info = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount = depth ? 2 : 1;
    info.pAttachments = att;
    info.subpassCount = 1;
    info.pSubpasses = &sub;
    VkRenderPass rp;
    VK(vkCreateRenderPass(device, &info, NULL, &rp));
    return rp;
}

static VkShaderModule module(const unsigned char *code, size_t size)
{
    uint32_t *words = malloc(size);
    memcpy(words, code, size);
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = size;
    info.pCode = words;
    VkShaderModule m;
    VK(vkCreateShaderModule(device, &info, NULL, &m));
    free(words);
    return m;
}

static VkPipeline make_pipeline(int state)
{
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = module(quad_vert_spv, sizeof(quad_vert_spv));
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = module(quad_frag_spv, sizeof(quad_frag_spv));
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth = 1;
    rs.cullMode = VK_CULL_MODE_NONE;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = state != ST_NODEPTH;
    ds.depthWriteEnable = state == ST_DEPTH_WRITE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState att = {0};
    att.colorWriteMask = 0xf;
    if (state == ST_DEPTH_TEST_BLEND) {
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = att.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        att.dstColorBlendFactor = att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.colorBlendOp = att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &att;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vi;
    info.pInputAssemblyState = &ia;
    info.pViewportState = &vp;
    info.pRasterizationState = &rs;
    info.pMultisampleState = &ms;
    info.pDepthStencilState = &ds;
    info.pColorBlendState = &cb;
    info.pDynamicState = &dy;
    info.layout = layout;
    info.renderPass = state == ST_NODEPTH ? rp_color : rp_depth;
    VkPipeline p;
    VK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, NULL, &p));
    return p;
}

static void barrier(VkCommandBuffer cmd)
{
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 1, &b, 0, NULL, 0, NULL);
}

static void to_general(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = image;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.subresourceRange = (VkImageSubresourceRange){aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, NULL, 0, NULL, 1, &b);
}

static void submit_wait(VkCommandBuffer cmd)
{
    VkSubmitInfo s = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &cmd;
    VK(vkQueueSubmit(queue, 1, &s, fence));
    VK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    VK(vkResetFences(device, 1, &fence));
}

static VkBuffer host_buffer(VkDeviceSize size, VkBufferUsageFlags usage, void **map)
{
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    VkBuffer buf;
    VK(vkCreateBuffer(device, &info, NULL, &buf));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, buf, &req);
    VkDeviceMemory mem = alloc(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkBindBufferMemory(device, buf, mem, 0));
    VK(vkMapMemory(device, mem, 0, size, 0, map));
    return buf;
}

static void begin_cmd(VkCommandBuffer cmd)
{
    VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cmd, &b));
}

static void record(VkCommandBuffer cmd, const struct op *ops, int nops)
{
    int t = -1, bound = -1;
    for (int i = 0; i < nops; i++) {
        const struct op *o = &ops[i];
        if (o->kind == OP_BEGIN) {
            t = o->target;
            bound = -1;
            VkRenderPassBeginInfo b = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            b.renderPass = wl.targets[t].depth ? rp_depth : rp_color;
            b.framebuffer = targets[t].fb;
            b.renderArea.extent = (VkExtent2D){(uint32_t)wl.targets[t].w, (uint32_t)wl.targets[t].h};
            vkCmdBeginRenderPass(cmd, &b, VK_SUBPASS_CONTENTS_INLINE);
            VkRect2D sc = b.renderArea;
            vkCmdSetScissor(cmd, 0, 1, &sc);
        } else if (o->kind == OP_VIEWPORT) {
            VkViewport v = {(float)o->rect[0], (float)o->rect[1], (float)o->rect[2], (float)o->rect[3], 0, 1};
            vkCmdSetViewport(cmd, 0, 1, &v);
        } else if (o->kind == OP_CLEAR) {
            VkClearAttachment a[2];
            int n = 0;
            if (o->clear_color) {
                a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                a[n].colorAttachment = 0;
                memcpy(a[n].clearValue.color.float32, o->color, sizeof(o->color));
                n++;
            }
            if (o->clear_depth) {
                a[n].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
                a[n].colorAttachment = 0;
                a[n].clearValue.depthStencil.depth = 1;
                a[n].clearValue.depthStencil.stencil = 0;
                n++;
            }
            VkClearRect r = {{{0, 0}, {(uint32_t)wl.targets[t].w, (uint32_t)wl.targets[t].h}}, 0, 1};
            if (o->rect[2]) r.rect = (VkRect2D){{o->rect[0], o->rect[1]}, {(uint32_t)o->rect[2], (uint32_t)o->rect[3]}};
            vkCmdClearAttachments(cmd, n, a, 1, &r);
        } else if (o->kind == OP_DRAW) {
            if (bound != o->state) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[o->state]);
                bound = o->state;
            }
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[o->src], 0, NULL);
            float pc[12] = {o->pos[0], o->pos[1], o->pos[2], o->pos[3], o->tint[0], o->tint[1], o->tint[2],
                            o->tint[3], o->uvoff[0], o->uvoff[1], (float)o->flip, 0};
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(pc), pc);
            vkCmdDraw(cmd, 4, 1, 0, 0);
        } else if (o->kind == OP_END) {
            vkCmdEndRenderPass(cmd);
            barrier(cmd);
        }
    }
}

static int vk_init(const char *dll, struct result *r)
{
    HMODULE m = load_dll(*dll ? dll : "vulkan-1.dll");
    gipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vkGetInstanceProcAddr");
    if (!gipa) {
        /* ローダーを通さず ICD を直に使う。 */
        typedef VkResult (VKAPI_PTR *negotiate_t)(uint32_t *);
        negotiate_t neg = (negotiate_t)(void *)GetProcAddress(m, "vk_icdNegotiateLoaderICDInterfaceVersion");
        uint32_t ver = 5;
        if (neg) neg(&ver);
        gipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vk_icdGetInstanceProcAddr");
    }
    if (!gipa) fail("no vkGetInstanceProcAddr in %s", dll);
    pvkCreateInstance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_2;
    app.pApplicationName = "swbench";
    VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &app;
    VK(pvkCreateInstance(&ii, NULL, &instance));
    trace("vk-instance");
#define LOADI(f) f = (PFN_##f)gipa(instance, #f); if (!f) fail("no %s", #f);
    FUNCS(LOADI)
    uint32_t count = 1;
    VkResult res = vkEnumeratePhysicalDevices(instance, &count, &physical);
    if (res != VK_SUCCESS && res != VK_INCOMPLETE) fail("vkEnumeratePhysicalDevices %d", res);
    if (!count) fail("no physical device");
    VkPhysicalDeviceDriverProperties drv = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &drv;
    vkGetPhysicalDeviceProperties2(physical, &p2);
    snprintf(r->driver, sizeof(r->driver), "%s|%s|%s", p2.properties.deviceName, drv.driverName, drv.driverInfo);
    for (char *c = r->driver; *c; c++) if (*c == ' ') *c = '_';
    vkGetPhysicalDeviceMemoryProperties(physical, &memprops);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, NULL);
    VkQueueFamilyProperties fam[16];
    if (count > 16) count = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, fam);
    uint32_t family = 0;
    while (family < count && !(fam[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    if (family == count) fail("no graphics queue");
    float prio = 1;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    VK(vkCreateDevice(physical, &di, NULL, &device));
    trace("vk-device");
#define LOADD(f) f = (PFN_##f)vkGetDeviceProcAddr(device, #f); if (!f) fail("no %s", #f);
    DFUNCS(LOADD)
    vkGetDeviceQueue(device, family, 0, &queue);

    rp_depth = make_render_pass(1);
    rp_color = make_render_pass(0);
    VkDescriptorSetLayoutBinding bind = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo sli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sli.bindingCount = 1;
    sli.pBindings = &bind;
    VkDescriptorSetLayout set_layout;
    VK(vkCreateDescriptorSetLayout(device, &sli, NULL, &set_layout));
    VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 48};
    VkPipelineLayoutCreateInfo pli = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &set_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &push;
    VK(vkCreatePipelineLayout(device, &pli, NULL, &layout));
    for (int s = 0; s < ST_COUNT; s++) pipelines[s] = make_pipeline(s);
    trace("vk-pipelines");

    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    int need_depth = 0;
    for (int i = 0; i < wl.ntargets; i++) need_depth |= wl.targets[i].depth;
    if (need_depth)
        make_image(W, H, VK_FORMAT_D16_UNORM, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT, &depth_image, &depth_view);
    for (int i = 0; i < wl.ntargets; i++) {
        make_image(wl.targets[i].w, wl.targets[i].h, VK_FORMAT_R8G8B8A8_UNORM, usage, VK_IMAGE_ASPECT_COLOR_BIT,
                   &targets[i].image, &targets[i].view);
        VkImageView views[2] = {targets[i].view, depth_view};
        VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = wl.targets[i].depth ? rp_depth : rp_color;
        fi.attachmentCount = wl.targets[i].depth ? 2 : 1;
        fi.pAttachments = views;
        fi.width = wl.targets[i].w;
        fi.height = wl.targets[i].h;
        fi.layers = 1;
        VK(vkCreateFramebuffer(device, &fi, NULL, &targets[i].fb));
    }
    make_image(TEX, TEX, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
               VK_IMAGE_ASPECT_COLOR_BIT, &sprite_image, &sprite_view);

    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkSampler sampler;
    VK(vkCreateSampler(device, &si, NULL, &sampler));
    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 + MAX_TARGETS};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 1 + MAX_TARGETS;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &ps;
    VkDescriptorPool pool;
    VK(vkCreateDescriptorPool(device, &dpi, NULL, &pool));
    for (int i = 0; i <= wl.ntargets; i++) {
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout;
        VK(vkAllocateDescriptorSets(device, &ai, &sets[i]));
        VkDescriptorImageInfo img = {sampler, i ? targets[i - 1].view : sprite_view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = sets[i];
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &img;
        vkUpdateDescriptorSets(device, 1, &w, 0, NULL);
    }

    VkCommandPoolCreateInfo cpi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpi.queueFamilyIndex = family;
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool cpool;
    VK(vkCreateCommandPool(device, &cpi, NULL, &cpool));
    VkCommandBuffer cmds[2];
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = cpool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 2;
    VK(vkAllocateCommandBuffers(device, &cai, cmds));
    frame_cmd = cmds[0];
    util_cmd = cmds[1];
    VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(device, &fci, NULL, &fence));
    trace("vk-fence");

    /* 最初の色・深度・素材の読み込み。 */
    void *map;
    VkBuffer staging = host_buffer(TEX * TEX * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &map);
    memcpy(map, sprite_pixels, TEX * TEX * 4);
    begin_cmd(util_cmd);
    VkImageSubresourceRange color_range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageSubresourceRange depth_range = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    to_general(util_cmd, sprite_image, VK_IMAGE_ASPECT_COLOR_BIT);
    if (need_depth) to_general(util_cmd, depth_image, VK_IMAGE_ASPECT_DEPTH_BIT);
    for (int i = 0; i < wl.ntargets; i++) to_general(util_cmd, targets[i].image, VK_IMAGE_ASPECT_COLOR_BIT);
    VkBufferImageCopy copy = {0};
    copy.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = (VkExtent3D){TEX, TEX, 1};
    vkCmdCopyBufferToImage(util_cmd, staging, sprite_image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    for (int i = 0; i < wl.ninit; i++) {
        const struct op *o = &wl.init[i];
        VkClearColorValue c;
        memcpy(c.float32, o->color, sizeof(o->color));
        vkCmdClearColorImage(util_cmd, targets[o->target].image, VK_IMAGE_LAYOUT_GENERAL, &c, 1, &color_range);
        if (o->clear_depth) {
            VkClearDepthStencilValue d = {1, 0};
            vkCmdClearDepthStencilImage(util_cmd, depth_image, VK_IMAGE_LAYOUT_GENERAL, &d, 1, &depth_range);
        }
    }
    barrier(util_cmd);
    VK(vkEndCommandBuffer(util_cmd));
    trace("vk-init-submit");
    submit_wait(util_cmd);
    trace("vk-init-waited");

    begin_cmd(frame_cmd);
    record(frame_cmd, wl.ops, wl.nops);
    VK(vkEndCommandBuffer(frame_cmd));
    snprintf(r->note, sizeof(r->note), "api=%u.%u.%u", VK_VERSION_MAJOR(p2.properties.apiVersion),
             VK_VERSION_MINOR(p2.properties.apiVersion), VK_VERSION_PATCH(p2.properties.apiVersion));
    return 1;
}

static void vk_frame(void)
{
    VkSubmitInfo s = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &frame_cmd;
    VK(vkQueueSubmit(queue, 1, &s, fence));
}

static void vk_finish(void)
{
    VK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    VK(vkResetFences(device, 1, &fence));
}

static int vk_readback(uint8_t *rgba)
{
    const struct target_desc *t = &wl.targets[wl.readback];
    void *map;
    VkBuffer buf = host_buffer((VkDeviceSize)t->w * t->h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &map);
    begin_cmd(util_cmd);
    VkBufferImageCopy copy = {0};
    copy.imageSubresource = (VkImageSubresourceLayers){VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = (VkExtent3D){(uint32_t)t->w, (uint32_t)t->h, 1};
    vkCmdCopyImageToBuffer(util_cmd, targets[wl.readback].image, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &copy);
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(util_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, NULL, 0, NULL);
    VK(vkEndCommandBuffer(util_cmd));
    submit_wait(util_cmd);
    memcpy(rgba, map, (size_t)t->w * t->h * 4);
    return 1;
}

static void vk_shutdown(void)
{
    vkDeviceWaitIdle(device);
}

const struct backend backend_vk = {"vk", vk_init, vk_frame, vk_finish, vk_readback, vk_shutdown};
