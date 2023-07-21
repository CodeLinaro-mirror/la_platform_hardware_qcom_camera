/* Copyright (c) 2013-2019, The Linux Foundation. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 *       copyright notice, this list of conditions and the following
 *       disclaimer in the documentation and/or other materials provided
 *       with the distribution.
 *     * Neither the name of The Linux Foundation nor the names of its
 *       contributors may be used to endorse or promote products derived
 *       from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
 * BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
 * OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN
 * IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Changes from Qualcomm Innovation Center are provided under the following license:
 *
 * Copyright (c) 2023 Qualcomm Innovation Center, Inc. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause-Clear
 *
 */

// System dependencies
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <linux/msm_ion.h>
#define MMAN_H <SYSTEM_HEADER_PREFIX/mman.h>
#include MMAN_H

// JPEG dependencies
#include "mm_jpeg_ionbuf.h"
#include <ion/ion.h>
#include <linux/dma-buf.h>
#include <BufferAllocator/BufferAllocatorWrapper.h>
#ifndef CAM_CACHE_OPS
#define CAM_CACHE_OPS
enum {
    CAM_CLEAN_CACHE,
    CAM_INV_CACHE,
    CAM_CLEAN_INV_CACHE
};
#define ION_IOC_CLEAN_CACHES CAM_CLEAN_CACHE
#define ION_IOC_INV_CACHES CAM_INV_CACHE
#define ION_IOC_CLEAN_INV_CACHES CAM_CLEAN_INV_CACHE
#endif //CAM_CACHE_OPS

/** buffer_allocate:
 *
 *  Arguments:
 *     @p_buffer: ION buffer
 *
 *  Return:
 *     buffer address
 *
 *  Description:
 *      allocates ION buffer
 *
 **/
void *buffer_allocate(buffer_t *p_buffer, int cached)
{
  void *l_buffer = NULL;
  BufferAllocator *allocator = NULL;
  char *dma_buf_heap_name = NULL;

   p_buffer->alloc.len = p_buffer->size;
   p_buffer->alloc.align = 4096;
   p_buffer->alloc.flags = (cached) ? ION_FLAG_CACHED : 0;
   p_buffer->alloc.heap_id_mask = ION_HEAP(ION_SYSTEM_HEAP_ID);
    dma_buf_heap_name = (char *)"qcom,system";

  /* Make it page size aligned */
  p_buffer->alloc.len = (p_buffer->alloc.len + 4095U) & (~4095U);
  // initialize a Buffer Allocator object
  allocator = CreateDmabufHeapBufferAllocator();
  p_buffer->ion_info_fd.fd = DmabufHeapAlloc(allocator, dma_buf_heap_name, p_buffer->alloc.len, 0, 0);
  if (p_buffer->ion_info_fd.fd < 0) {
    LOGE("Error: DmabufHeapAlloc failed len %zu",
      p_buffer->alloc.len);
    goto ION_ALLOC_FAILED;
  }

  p_buffer->ion_info_fd.handle = p_buffer->alloc.handle;
  p_buffer->ion_info_fd.handle = p_buffer->ion_info_fd.fd;

  p_buffer->p_pmem_fd = p_buffer->ion_info_fd.fd;

  l_buffer = mmap(NULL, p_buffer->alloc.len, PROT_READ  | PROT_WRITE,
    MAP_SHARED,p_buffer->p_pmem_fd, 0);

  if (l_buffer == MAP_FAILED) {
    LOGE("ION_MMAP_FAILED: %s (%d)",
      strerror(errno), errno);
    goto ION_MAP_FAILED;
  }
  if (allocator) {
    FreeDmabufHeapBufferAllocator(allocator);
  }

  return l_buffer;

ION_MAP_FAILED:
  close(p_buffer->ion_info_fd.fd);
ION_ALLOC_FAILED:
  if (allocator) {
    FreeDmabufHeapBufferAllocator(allocator);
  }
  return NULL;

}

/** buffer_deallocate:
 *
 *  Arguments:
 *     @p_buffer: ION buffer
 *
 *  Return:
 *     buffer address
 *
 *  Description:
 *      deallocates ION buffer
 *
 **/
int buffer_deallocate(buffer_t *p_buffer)
{
  int lrc = 0;
  size_t lsize = (p_buffer->size + 4095U) & (~4095U);

  lrc = munmap(p_buffer->addr, lsize);

  close(p_buffer->ion_info_fd.fd);

  return lrc;
}

/** buffer_invalidate:
 *
 *  Arguments:
 *     @p_buffer: ION buffer
 *
 *  Return:
 *     error val
 *
 *  Description:
 *      Invalidates the cached buffer
 *
 **/
int buffer_invalidate(buffer_t *p_buffer)
{
  return buffer_cache_ops(p_buffer, ION_IOC_INV_CACHES);
}

/** buffer_clean:
 *
 *  Arguments:
 *     @p_buffer: ION buffer
 *
 *  Return:
 *     error val
 *
 *  Description:
 *      Clean the cached buffer
 *
 **/
int buffer_clean(buffer_t *p_buffer)
{
  return buffer_cache_ops(p_buffer, ION_IOC_CLEAN_CACHES);
}

int buffer_cache_ops(buffer_t *p_buffer, uint32_t cmd)
{
  int lrc = 0;
  struct dma_buf_sync buf_sync_start;
  struct dma_buf_sync buf_sync_end;

  /* ION_IOC_CLEAN_CACHES-->call the DMA_BUF_IOCTL_SYNC IOCTL with flags DMA_BUF_SYNC_START
     and DMA_BUF_SYNC_WRITE and then call the DMA_BUF_IOCTL_SYNC IOCTL with flags DMA_BUF_SYNC_END
     and DMA_BUF_SYNC_WRITE
     ION_IOC_INV_CACHES-->call the DMA_BUF_IOCTL_SYNC IOCT with flags DMA_BUF_SYNC_START and
     DMA_BUF_SYNC_WRITE and then call the DMA_BUF_IOCTL_SYNC IOCT with flags DMA_BUF_SYNC_END
     and DMA_BUF_SYNC_READ
  */

  switch (cmd) {
  case CAM_INV_CACHE:
    buf_sync_start.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE;
    buf_sync_end.flags   = DMA_BUF_SYNC_END   | DMA_BUF_SYNC_READ;
    break;
  case CAM_CLEAN_CACHE:
    buf_sync_start.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE;
    buf_sync_end.flags   = DMA_BUF_SYNC_END   | DMA_BUF_SYNC_WRITE;
    break;
  default:
  case CAM_CLEAN_INV_CACHE:
    buf_sync_start.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW;
    buf_sync_end.flags   = DMA_BUF_SYNC_END   | DMA_BUF_SYNC_RW;
    break;
  }

  lrc = ioctl(p_buffer->ion_info_fd.fd, DMA_BUF_IOCTL_SYNC, &buf_sync_start.flags);
  if (lrc) {
      LOGE("Failed first DMA_BUF_IOCTL_SYNC start\n");
  }
  lrc = ioctl(p_buffer->ion_info_fd.fd, DMA_BUF_IOCTL_SYNC, &buf_sync_end.flags);
  if (lrc) {
      LOGE("Failed first DMA_BUF_IOCTL_SYNC End\n");
  }
  return lrc;
}
