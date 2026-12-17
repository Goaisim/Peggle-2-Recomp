#pragma once

#import <Metal/Metal.h>
#include <cstdint>

id<MTLCommandQueue> PeggleNativeQueue();
void PeggleCommitNative(id<MTLCommandBuffer> cmd, id<MTLTexture> frame, uint32_t draws);
