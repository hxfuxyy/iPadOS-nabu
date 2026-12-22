/* one request, if there is one: called from core 0's watch loop while the kernel runs */
static void
block_poll(void)
{
	uint64_t ask = (uint64_t)(uintptr_t)&block_shared.ask;
	uint32_t request, part, op;
	uint64_t lba, count, bytes, started;
	efi_status s = 0x8000000000000002ULL;

	flush_dcache(ask, ask + sizeof(block_shared.ask));
	request = block_shared.ask.request;
	if (request == block_shared.answer.answered) {
		return;
	}
	part = block_shared.ask.part;
	lba = block_shared.ask.lba;
	count = block_shared.ask.count;
	op = block_shared.ask.op;
	started = READ_SYSREG(CNTVCT_EL0);
	bytes = 0;
	if ((int)part == block_data_part && block_data_part >= 0) {
		if (hc_list_is_uefis()) {
			uint64_t sync_bytes = (op != BLOCK_OP_FLUSH && count <= BLOCK_BUFFER_SIZE / 4096)
			    ? count * 4096 : 0;
			if (sync_bytes != 0) {
				flush_dcache((uint64_t)(uintptr_t)block_dma_buffer,
				    (uint64_t)(uintptr_t)block_dma_buffer + sync_bytes);
			}
			s = dsu_data_request(block_bios[part], op, lba, count, block_dma_buffer, BLOCK_BUFFER_SIZE,
			    block_data_writable);
			if (sync_bytes != 0 && op == BLOCK_OP_READ) {
				flush_dcache((uint64_t)(uintptr_t)block_dma_buffer,
				    (uint64_t)(uintptr_t)block_dma_buffer + sync_bytes);
			}
			if (!EFI_ERROR(s) && op != BLOCK_OP_FLUSH) {
				bytes = count * 4096;
			}
		}
	} else
	if (part < block_shared.parts && count != 0 && count <= BLOCK_BUFFER_SIZE / block_shared.part[part].block_size &&
	    lba < block_shared.part[part].blocks && count <= block_shared.part[part].blocks - lba) {
		efi_block_io *bio = block_bios[part];

		bytes = count * block_shared.part[part].block_size;
		if (!hc_list_is_uefis()) {
			if (hc_refused_reads++ < 4) {
				print("ufs: a read asked for while the kernel's own transfer list is in the controller: refused\n");
			}
			s = 0x800000000000000FULL;
			bytes = 0;
		} else if ((int)part == block_dsu_part) {
			if (op != BLOCK_OP_READ) {
				s = 0x800000000000000FULL;
				bytes = 0;
			} else {
				flush_dcache((uint64_t)(uintptr_t)block_dma_buffer, (uint64_t)(uintptr_t)block_dma_buffer + bytes);
				s = dsu_read(bio, lba * 4096, bytes, block_dma_buffer);
				flush_dcache((uint64_t)(uintptr_t)block_dma_buffer, (uint64_t)(uintptr_t)block_dma_buffer + bytes);
			}
		} else if (op == BLOCK_OP_WRITE) {
			if (block_write_part < 0 || part != (uint32_t)block_write_part || lba < BLOCK_WRITE_FIRST) {
				if (block_writes_refused++ < 8) {
					print("ufs: a write of %d blocks from %d of %s: REFUSED\n", count, lba,
					    block_shared.part[part].name);
				}
				s = 0x800000000000000FULL;
				bytes = 0;
			} else {
				uint32_t want;

				flush_dcache((uint64_t)(uintptr_t)block_dma_buffer,
				    (uint64_t)(uintptr_t)block_dma_buffer + bytes);
				want = ufs_crc32(block_dma_buffer, bytes);
				s = bio->write_blocks(bio, bio->media->media_id, lba, bytes, block_dma_buffer);
				if (!EFI_ERROR(s)) {
					if (bio->flush_blocks != NULL) {
						s = bio->flush_blocks(bio);
					}
					if (!EFI_ERROR(s)) s = bio->read_blocks(bio, bio->media->media_id, lba, bytes, block_dma_buffer);
					flush_dcache((uint64_t)(uintptr_t)block_dma_buffer,
					    (uint64_t)(uintptr_t)block_dma_buffer + bytes);
					if (!EFI_ERROR(s) && ufs_crc32(block_dma_buffer, bytes) != want) {
						print("ufs: %d blocks from %d of darwin read back DIFFERENT\n",
						    count, lba);
						s = 0x800000000000000AULL;
					}
				}
				if (!EFI_ERROR(s)) {
					block_writes++;
					block_write_bytes += bytes;
				}
			}
		} else if (op == BLOCK_OP_READ) {
			flush_dcache((uint64_t)(uintptr_t)block_dma_buffer, (uint64_t)(uintptr_t)block_dma_buffer + bytes);
			s = bio->read_blocks(bio, bio->media->media_id, lba, bytes, block_dma_buffer);

			flush_dcache((uint64_t)(uintptr_t)block_dma_buffer, (uint64_t)(uintptr_t)block_dma_buffer + bytes);
		} else {
			bytes = 0;
		}
	}
	block_shared.answer.status = (int64_t)s;
	block_shared.answer.ticks += READ_SYSREG(CNTVCT_EL0) - started;
	if (EFI_ERROR(s)) {
		block_shared.answer.failed++;
	} else {
		block_shared.answer.served++;
		block_shared.answer.bytes += bytes;
	}
#if defined(__aarch64__) || defined(__arm64__)
	__asm__ volatile ("dmb sy" ::: "memory");
#else
	__asm__ volatile ("" ::: "memory");
#endif
	block_shared.answer.answered = request;
	clean_dcache((uint64_t)(uintptr_t)&block_shared.answer,
	    (uint64_t)(uintptr_t)&block_shared.answer + sizeof(block_shared.answer));
	if (!EFI_ERROR(s) && block_shared.answer.served == 1) {
		print("ufs: resident service online (request %d)\n", (uint64_t)request);
	}
}
