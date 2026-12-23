import assert from "node:assert/strict";
import {createHash} from "node:crypto";

// Mesa 25.0.3 src/vulkan/runtime/vk_android.c 的两个格式转换函数。
// 只增加 HAL_PIXEL_FORMAT_BGRA_8888 ↔ VK_FORMAT_B8G8R8A8_UNORM。
// RGBX 和 RGBA 共用 VkFormat 37；反向查询仍须返回 RGBA。
const formats = [[1, 37], [2, 37], [3, 23], [4, 4], [5, 44], [22, 97], [43, 64],
                 [48, 124], [49, 125], [50, 129], [51, 126], [52, 130], [53, 127], [56, 9]];

export function mapTurnipBgra(driver) {
    // 仅适用于 v3 内置的 AArch64 Turnip，代码段 VA 比文件偏移大 0x1000。
    assert.equal(createHash("sha256").update(driver).digest("hex"),
        "27f098b7e08e256922f6e4e95cd2468106d1b8cde119f734edc5e2b75d105c4d",
        "Turnip 版本不匹配，需重新核对 BGRA 格式映射");
    const data = Buffer.from(driver);
    function lookup(start, end, column) {
        const limit = Math.max(...formats.map(pair => pair[column]));
        // cmp w0,#limit; b.hi unknown; adr x8,table; ldrb w0,[x8,w0,uxtw]; ret
        // unknown: mov w0,wzr; ret。表内未定义项同样返回 0，沿用外部 YUV 查询。
        const code = [0x7100001f | (limit << 10), 0x54000088, 0x100000a8, 0x38604900,
                      0xd65f03c0, 0x2a1f03e0, 0xd65f03c0];
        const table = start + code.length * 4;
        assert(table + limit < end);
        code.forEach((word, index) => data.writeUInt32LE(word, start + index * 4));
        data.fill(0, table, table + limit + 1);
        for (const pair of formats) data[table + pair[column]] ||= pair[1 - column];
    }
    lookup(0x706018, 0x7060f8, 0);
    lookup(0x7060f8, 0x7061d0, 1);
    return data;
}
