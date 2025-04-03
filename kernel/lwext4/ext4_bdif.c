/*
 * Copyright (c) 2015 Grzegorz Kostka (kostka.grzegorz@gmail.com)
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 *   notice, this list of conditions and the following disclaimer in the
 *   documentation and/or other materials provided with the distribution.
 * - The name of the author may not be used to endorse or promote products
 *   derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "ext4/ext4_config.h"
#include "ext4/ext4_blockdev.h"
#include "ext4/ext4_errno.h"

#include "fs/bio.h"
#include "proc/proc.h"
#include "memlayout.h"

/**********************BLOCKDEV INTERFACE**************************************/
static int blockdev_open(struct ext4_blockdev *bdev);
static int blockdev_bread(struct ext4_blockdev *bdev, void *buf,
                          uint64_t blk_id, uint32_t blk_cnt);
static int blockdev_bwrite(struct ext4_blockdev *bdev, const void *buf,
                           uint64_t blk_id, uint32_t blk_cnt);
static int blockdev_close(struct ext4_blockdev *bdev);
static int blockdev_lock(struct ext4_blockdev *bdev);
static int blockdev_unlock(struct ext4_blockdev *bdev);

/******************************************************************************/
struct ext4_blockdev blockdev;
static volatile bool isInstanced = 0;
static uint8_t blockdev_ph_bbuf[BSIZE];
static struct ext4_blockdev_iface blockdev_iface;
/******************************************************************************/
static int blockdev_open(struct ext4_blockdev *bdev) {
  blockdev.bdif->ph_bcnt = blockdev.part_size / blockdev.bdif->ph_bsize;
  return EOK;
}

/******************************************************************************/

static int blockdev_bread(struct ext4_blockdev *bdev, void *buf,
                          uint64_t blk_id, uint32_t blk_cnt) {
  for (int i = 0; i < blk_cnt; i++) {
    struct buf *b = bread(0, blk_id + i);
    // int ret = 0;
    if ((uint64)buf > USTACKBASE)
      memcpy((void *)buf + i * BSIZE, b->data, BSIZE);
    else
      copyout(getproc()->pagetable, (void *)buf + i * BSIZE, b->data, BSIZE);
    brelse(b);
  }

  return EOK;
}

/******************************************************************************/
static int blockdev_bwrite(struct ext4_blockdev *bdev, const void *buf,
                           uint64_t blk_id, uint32_t blk_cnt) {
  for (int i = 0; i < blk_cnt; i++) {
    struct buf *b = bread(0, blk_id + i);
    memcpy(b->data, buf + i * BSIZE, BSIZE);
    bwrite(b);
    brelse(b);
  }
  return EOK;
}
/******************************************************************************/
static int blockdev_close(struct ext4_blockdev *bdev) { return EOK; }

//没有上锁的必要，fd和bio都有睡眠锁，不会产生读写冲突
static int blockdev_lock(struct ext4_blockdev *bdev) {
  // acquiresleep(&bdev->blockdev_lock);
  return EOK;
}

static int blockdev_unlock(struct ext4_blockdev *bdev) {
  // releasesleep(&bdev->blockdev_lock);
  return EOK;
}

/******************************************************************************/
struct ext4_blockdev *ext4_blockdev_get(void) {
  if (isInstanced == 0) {
    isInstanced = 1;
    EXT4_BLOCKDEV_DYNAMIC_INSTANCE(
        blockdev, BSIZE, 524287, blockdev_open, blockdev_bread, blockdev_bwrite,
        blockdev_close, blockdev_lock, blockdev_unlock);
  }
  return &blockdev;
}
/******************************************************************************/
