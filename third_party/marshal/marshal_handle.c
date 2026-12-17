#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

#define MARSHAL_MOVE_MEMORY_MAX 256

MarshalHandleHeader *marshal_handle_create_empty(size_t expected_size)
{
	MarshalHandleHeader *h;
	uint i;
	if(expected_size > 0x1000000) //* do not pre allocate too much memory as that may cause issues *//
		expected_size = 0x1000000;
	h = malloc((sizeof *h) + expected_size);
	if(h == NULL)
		return NULL;
	for(i = 0; i < MARSHAL_BT_COUNT; i++)
	{
		h->sections[i].inserts = NULL;
		h->sections[i].base_pointer = NULL;
		h->sections[i].base_size = 0;
		h->sections[i].base_allocated = 0;
		h->sections[i].size = 0;
	}
	h->flags = MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	h->memory_layout = FALSE;
	h->pool_memory.allocated = expected_size;
	h->pool_memory.next = NULL;
	h->pool_memory.used = 0;
	h->pointer_next = 1;
#ifdef MARSHAL_VIRTUALIZATION_ENABLED
	h->pvirtualization_user = NULL;
	h->pvirtualization_func = NULL;
#endif
	h->type_next[MARSHAL_BT_STRUCT] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT - MARSHAL_TYPE_CUSTOM_ID_GAP;
	h->type_next[MARSHAL_BT_UNION] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION - MARSHAL_TYPE_CUSTOM_ID_GAP;
	h->type_next[MARSHAL_BT_ENUM_ORDERD] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD - MARSHAL_TYPE_CUSTOM_ID_GAP;
	h->type_next[MARSHAL_BT_ENUM_UNORDERD] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD - MARSHAL_TYPE_CUSTOM_ID_GAP;
	return h;
}



MarshalHandleHeader *marshal_handle_create_root(size_t expected_size, char *root_name, uint8 unit, char *comment)
{
	MarshalHandleHeader *h;
	uint8 *memory_pool, *end;
	size_t struct_size, header_size;
	uint i;
	struct_size = marshal_struct_pack_sizeof(root_name, comment);
	if(expected_size < (struct_size + 11) << 2)
		expected_size = (struct_size + 11) << 2;
	if(expected_size > 0x1000000) //* do not pre allocate too much memory as that may cause issues *//
		expected_size = 0x1000000;
	h = malloc((sizeof *h) + expected_size);
	if(h == NULL)
		return NULL;
	for(i = 0; i < MARSHAL_BT_COUNT; i++)
	{
		h->sections[i].inserts = NULL;
		h->sections[i].base_pointer = NULL;
		h->sections[i].base_size = 0;
		h->sections[i].base_allocated = 0;
		h->sections[i].size = 0;
	}
	if(expected_size > 1 << 16)
		header_size = 1 << 16;
	else
		header_size = expected_size >> 2;
		
	memory_pool = (uint8 *)&h[1];
	h->sections[MARSHAL_BT_STRUCT].base_pointer = memory_pool;
	h->sections[MARSHAL_BT_STRUCT].base_size = struct_size;
	h->sections[MARSHAL_BT_STRUCT].size = struct_size;
	h->sections[MARSHAL_BT_STRUCT].base_allocated = header_size;
	marshal_struct_pack(h->sections[MARSHAL_BT_STRUCT].base_pointer, MARSHAL_TYPE_ROOT_STRUCT, root_name, comment, unit);
	marshal_struct_pack_size(h->sections[MARSHAL_BT_STRUCT].base_pointer, struct_size);

	h->sections[MARSHAL_BT_ALLOCATION].base_pointer = &memory_pool[header_size];
	h->sections[MARSHAL_BT_ALLOCATION].base_allocated = expected_size >> 2;
	end = marshal_pack_allocation_pack(h->sections[MARSHAL_BT_ALLOCATION].base_pointer, 0, MARSHAL_TYPE_ROOT_STRUCT, MARSHAL_ALLOCATION_ROOT_ID, NULL, 0);
	h->sections[MARSHAL_BT_ALLOCATION].base_size = h->sections[MARSHAL_BT_ALLOCATION].size = end - h->sections[MARSHAL_BT_ALLOCATION].base_pointer;
	h->flags = MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	h->memory_layout = NULL;
	h->pool_memory.allocated = expected_size;
	h->pool_memory.next = NULL;
	h->pool_memory.used = header_size + (expected_size >> 2);
	h->pointer_next = MARSHAL_ALLOCATION_ROOT_ID + 1;
#ifdef MARSHAL_VIRTUALIZATION_ENABLED
	h->pvirtualization_user = NULL;
	h->pvirtualization_func = NULL;
#endif
	h->type_next[MARSHAL_BT_STRUCT] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT;
	h->type_next[MARSHAL_BT_UNION] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION - MARSHAL_TYPE_CUSTOM_ID_GAP;
	h->type_next[MARSHAL_BT_ENUM_ORDERD] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD - MARSHAL_TYPE_CUSTOM_ID_GAP;
	h->type_next[MARSHAL_BT_ENUM_UNORDERD] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD - MARSHAL_TYPE_CUSTOM_ID_GAP;
	return h;
}



MarshalHandleHeader *marshal_handle_create_static(MarshalHandleHeader *stack_handle, uint8 *data, size_t size, MarshalVerificationLevel verify)
{
	MarshalHandleHeader *h;
	MarshalHandleSection *s;
	size_t starts[MARSHAL_BT_COUNT + 1 + 100], section_size;
	uint i;
	h = stack_handle;
	starts[0] = 0;
	starts[MARSHAL_BT_COUNT] = size;
	if(!marshal_verify(data, size, starts, h->type_next, &h->pointer_next, verify))
		return NULL;

	for(i = 0; i < MARSHAL_BT_COUNT; i++)
	{
		s = &h->sections[i];
		section_size = starts[i + 1] - starts[i];
		s->inserts = NULL;
		if(section_size != 0)
		{
			s->base_pointer = &data[starts[i]];
			s->base_allocated = s->base_size = s->size = section_size;		
		}else
		{
			s->base_pointer = NULL;
			s->base_allocated = s->base_size = s->size = 0;	
		}
	}

	h->flags = MARSHAL_HF_STATIC_HEADER |
				MARSHAL_HF_STATIC_DATA |
				MARSHAL_HF_BASE_WRITE_PROTECTED_HEADER |
				MARSHAL_HF_BASE_WRITE_PROTECTED_DATA |
				MARSHAL_HF_STACK_HEADER |
				MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	h->memory_layout = FALSE;
	h->pool_memory.used = h->pool_memory.allocated = size & ~0x80000000;
	h->pool_memory.next = NULL;
#ifdef MARSHAL_VIRTUALIZATION_ENABLED
	h->pvirtualization_user = NULL;
	h->pvirtualization_func = NULL;
#endif
	return h;
}

MarshalHandleHeader *marshal_handle_read_file(char *file_name, size_t expected_growth, MarshalVerificationLevel verify)
{
	MarshalHandleHeader *h;
	FILE *f;
	size_t size, output;
	uint8 *buffer;
	f = fopen(file_name, "rb");
	if(f == NULL)
	{
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	if(size == 0)
	{
		fclose(f);
		return NULL;
	}
	rewind(f);
	if(size + expected_growth >= 0x80000000)
		expected_growth = 0;
	buffer = malloc(sizeof(MarshalHandleHeader) + size + expected_growth);
	if(buffer == NULL)
		return NULL;
	output = fread(&buffer[sizeof(MarshalHandleHeader)], 1, size, f);
	fclose(f);
	if(size != output)
	{
		free(buffer);
		return NULL;
	}
	h = marshal_handle_create_static((MarshalHandleHeader *)buffer, &buffer[sizeof(MarshalHandleHeader)], size, verify);
	if(h == NULL)
	{
		free(buffer);
		return NULL;
	}
	h->flags = MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	h->pool_memory.used = size;
	h->pool_memory.allocated = size + expected_growth;
	return h;
}


MarshalHandleHeader *marshal_handle_read_buffer(uint8 *buffer, size_t size, size_t expected_growth, MarshalVerificationLevel verify)
{
	MarshalHandleHeader *h;
	uint8 *b;
	if(size + expected_growth >= 0x80000000)
		expected_growth = 0;
	b = malloc(sizeof(MarshalHandleHeader) + size + expected_growth);
	if(b == NULL)
	{
		expected_growth = 0;
		b = malloc(sizeof(MarshalHandleHeader) + size);
		if(b == NULL)
			return NULL;
	}
	memcpy(&b[sizeof(MarshalHandleHeader)], buffer, size);
	h = marshal_handle_create_static((MarshalHandleHeader *)b, &b[sizeof(MarshalHandleHeader)], size, verify);
	if(h == NULL)
	{
		free(b);
		return NULL;
	}
	h->flags = MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	h->pool_memory.used = size;
	h->pool_memory.allocated = size + expected_growth;
	return h;
}



void marshal_handle_write_buffer(MarshalHandleHeader *h, uint8 *data)
{
	MarshalMemoryInsertHead *insert;
	size_t base_pos = 0, progress = 0, add;
	MarshalHandleSection *section;
	uint section_id;
	for(section_id = 0; section_id < MARSHAL_BT_COUNT; section_id++)
	{
		section = &h->sections[section_id];
		if(section->size != 0)
		{
			base_pos = 0;
			for(insert = section->inserts; insert != NULL; insert = insert->next)
			{
				add = insert->start - base_pos; // gap
				if(add > 0)
				{
					memcpy(&data[progress], &section->base_pointer[base_pos], add);
					base_pos += add;
					progress += add;
				}
				add = insert->size; // gap
				if(add > 0)
				{
					memcpy(&data[progress], &insert[1], insert->size);
					progress += add;
				}
				base_pos = insert->end;
			}
			if(base_pos < section->base_size)
			{
				add = section->base_size - base_pos;
				memcpy(&data[progress], &section->base_pointer[base_pos], add);
				progress += add;
			}
		}
	}
}

boolean marshal_handle_write_function(MarshalHandleHeader *h, boolean (*func)(uint8 *data, size_t progress, size_t size, void *user), void *user)
{
	MarshalMemoryInsertHead *insert;
	size_t base_pos = 0, progress = 0, add;
	MarshalHandleSection *section;
	uint section_id;
	for(section_id = 0; section_id < MARSHAL_BT_COUNT; section_id++)
	{
		
		section = &h->sections[section_id];
		if(section->size != 0)
		{
			base_pos = 0;
			for(insert = section->inserts; insert != NULL; insert = insert->next)
			{
				add = insert->start - base_pos; // gap
				if(add > 0)
				{
					if(!func(&section->base_pointer[base_pos], progress, add, user))
						return FALSE;
					base_pos += add;
					progress += add;
				}
				add = insert->size; // gap
				if(add > 0)
				{
					if(!func((uint8 *)&insert[1], progress, add, user))
						return FALSE;
					progress += add;
				}
				base_pos = insert->end;
			}
			if(base_pos < section->base_size)
			{
				add = section->base_size - base_pos;
				if(!func(&section->base_pointer[base_pos], progress, add, user))
					return FALSE;
				progress += add;
			}
		}
	}
	return TRUE;
}

boolean marshal_handle_write_to_file_func(uint8 *data, size_t progress, size_t size, void *user)
{
	return size == fwrite(data, 1, size, user);
}

boolean marshal_handle_write_to_file(MarshalHandleHeader *h, char *file_name)
{
	boolean output;
	FILE *f;
	f = fopen(file_name, "wb");
	if(f == NULL)
		return FALSE;
	output = marshal_handle_write_function(h, marshal_handle_write_to_file_func, f);
	fclose(f);
	return output;
}

boolean marshal_handle_write_to_handle(MarshalHandleHeader *h, FILE *handle)
{
	return marshal_handle_write_function(h, marshal_handle_write_to_file_func, handle);
}

boolean marshal_print_serialized_func(uint8 *data, size_t progress, size_t size, void *user)
{
	uint i = 0;
	if(progress == 0)
		printf("%u", (uint)data[i++]);
	while(i < size)
		printf(", %u", (uint)data[i++]);
	return TRUE;
}

void marshal_print_serialized(MarshalHandleHeader *h)
{
	marshal_handle_write_function(h, marshal_print_serialized_func, NULL);
}

size_t marshal_handle_write_buffer_size(MarshalHandleHeader *h)
{
	size_t output = 0;
	uint i;
	for(i = 0; i < MARSHAL_BT_COUNT; i++)
		output += h->sections[i].size;
	return output;
}


void marshal_handle_free(MarshalHandleHeader *h)
{
	MarshalPoolHeader *pool, *next, **prev;
	prev = &h->pool_memory.next;
	for(pool = h->pool_memory.next; pool != NULL; pool = next) /* remove all the links that have the highest bet set becaus they are not to be freed */
	{
		if(pool->allocated & (1u << 31))
			*prev = pool->next;
		else
			prev = &pool->next;
		next = pool->next;
	}
	for(pool = h->pool_memory.next; pool != NULL; pool = next)
	{
		next = pool->next;
		free(pool);
	}
	if(!(h->flags & MARSHAL_HF_STACK_HEADER))
		free(h);
}

boolean marshal_handle_updated(MarshalHandleHeader *h, boolean reset, boolean header, boolean data)
{
	uint32 flags;
	flags = h->flags;
	if(reset)
		h->flags &= ~(MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA);
	return (header && (flags & MARSHAL_HF_UPDATED_HEADER)) ||
			(data && (flags & MARSHAL_HF_UPDATED_DATA));
}


void *marshal_handle_memory_allocate(MarshalHandleHeader *h, size_t *output_size, size_t min_size, size_t preferable_size) // FIX ME!
{
	MarshalPoolHeader *pool;
	uint8 *pos;
	size_t allocation, allocation_count = 0;
	size_t aligned_min = (min_size + sizeof(uint64) - 1) & ~(size_t)7;
	if(preferable_size < aligned_min)
		preferable_size = aligned_min;
	pool = &h->pool_memory;
	while(TRUE)
	{
		size_t pool_alloc = pool->allocated & ~0x80000000u;
		if(pool_alloc > pool->used && pool_alloc - pool->used >= aligned_min)
		{
			size_t avail = pool_alloc - pool->used;
			size_t take = avail;
			if(take > preferable_size)
				take = preferable_size;
			take = (take + sizeof(uint64) - 1) & ~(size_t)7;
			if(take > avail)
				take = avail & ~(size_t)7;
			if(take >= aligned_min)
			{
				pos = (uint8 *)&pool[1];
				pos = &pos[pool->used];
				pool->used += (uint32)take;
				*output_size = take;
				return pos;
			}
		}
		if(pool->next == NULL)
		{
			size_t min_total = aligned_min + sizeof(MarshalPoolHeader);
			size_t pref_total = preferable_size + sizeof(MarshalPoolHeader);
			if(min_total < aligned_min || aligned_min >= 0x80000000u)
				return NULL;
			allocation = (size_t)4096 << (allocation_count < 18 ? allocation_count : 18);
			if(pref_total > allocation)
				allocation = pref_total;
			allocation = ((allocation + 4095) >> 12) << 12;
			if(allocation < min_total)
				allocation = min_total;
			if(allocation - sizeof(MarshalPoolHeader) >= 0x80000000u)
				allocation = min_total;
			if(allocation - sizeof(MarshalPoolHeader) >= 0x80000000u)
				return NULL;
			pool = malloc(allocation);
			if(pool == NULL)
			{
				allocation = min_total;
				pool = malloc(allocation);
				if(pool == NULL)
					return NULL;
			}
			pool->allocated = (uint32)(allocation - sizeof(MarshalPoolHeader));
			pool->next = h->pool_memory.next;
			h->pool_memory.next = pool;
			pool->used = (uint32)aligned_min;
			*output_size = aligned_min;
			return &pool[1]; 
		}
		allocation_count++;
		pool = pool->next;
	}
}


boolean marshal_handle_memory_free(MarshalHandleHeader *h, uint8 *pointer, size_t size) /* atempt to re use memory */
{
	MarshalPoolHeader *pool, **prev;
	uint8 *end;
	pool = &h->pool_memory;
	end = &pointer[size];
	while(TRUE)
	{
		if(end == (uint8 *)(&pool[1]) + pool->used)
		{
			pool->used -= size;
			return TRUE;
		}
		if(pool->next == NULL)
		{
			if(size > sizeof(MarshalMemoryInsertHead) + sizeof(MarshalPoolHeader))
			{
				MarshalPoolHeader *pool_header;
				pool_header = (MarshalPoolHeader *)pointer;
				pool_header->allocated = size - sizeof(MarshalPoolHeader);
				pool_header->used = 0;
				pool_header->next = h->pool_memory.next;
				h->pool_memory.next = pool_header;
			}
			return TRUE;
		}
		prev = &pool->next;
		pool = pool->next;
		if((uint8 *)(&pool[1]) == pointer && ((size == pool->used && size >= (1 << 20)) || pool->used == 0x80000000))
		{
			*prev = pool->next;
			free(pool);
			return TRUE;
		}
	}
	return FALSE;
}



uint8 *marshal_handle_pointer_get(MarshalHandleHeader *h, size_t max_size)
{
	size_t prefered_size;
	if(h->sections[0].inserts != NULL)
	{
		printf("Marshal Error: Handle already initialized\n");
		return NULL;
	}	
	if(h->pool_memory.allocated > max_size)
		prefered_size = max_size + ((h->pool_memory.allocated - max_size) >> 1);
	else
		prefered_size = max_size >> 1;

	h->flags |= MARSHAL_HF_UPDATED_HEADER |
				MARSHAL_HF_UPDATED_DATA |
				MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	h->sections[0].base_pointer = marshal_handle_memory_allocate(h, &h->sections[0].base_allocated, max_size, prefered_size);
	return h->sections[0].base_pointer;
}

int marshal_handle_pointer_return(MarshalHandleHeader *h, size_t final_size, MarshalVerificationLevel verify)
{
	MarshalHandleSection *s, *s2;
	size_t starts[MARSHAL_BT_COUNT + 1], size, original_size;
	uint32 pointer_highest;
	uint8 *pointer;
	uint i;
	if(!marshal_verify(h->sections[0].base_pointer, final_size, starts, h->type_next, &pointer_highest, verify))
		return FALSE;
	pointer = h->sections[0].base_pointer;
	original_size = h->sections[0].base_allocated;

	starts[MARSHAL_BT_COUNT] = final_size;
	for(i = 0; i < MARSHAL_BT_COUNT; i++)
	{
		size = starts[i + 1] - starts[i];
		if(size != 0)
		{
			s = &h->sections[i];
			s->base_pointer = &pointer[starts[i]];
			s->size = s->base_size = s->base_allocated = size;
		}else
		{
			s2 = &h->sections[i];
			s2->base_pointer = NULL;
			s2->size = s2->base_size = s2->base_allocated = size;
		}
	}
	s->base_allocated += original_size - final_size;
	return TRUE;
}

uint8 *marshal_handle_memory_find(MarshalHandleHeader *h, uint section_id, size_t start, size_t *size)
{
	MarshalHandleSection *section;
	MarshalMemoryInsertHead *insert;
	size_t base_pos, progress, add;
	uint8 *data;
	progress = 0;
	base_pos = 0;
	section = &h->sections[section_id];
	if(start >= section->size)
		return NULL;
	for(insert = section->inserts; insert != NULL; insert = insert->next)
	{
		add = insert->start - base_pos; // gap
		if(start >= progress && start < progress + add)
		{
			*size = insert->start - base_pos + start - progress;
			data = section->base_pointer;
			return &data[base_pos + start - progress];
 		}
		base_pos += add;
		progress += add;
		add = insert->size; // gap
		if(start >= progress && start < progress + add)
		{
			*size = add - (start - progress);		
			data = (uint8 *)&insert[1];
			return &data[start - progress];
 		}
		base_pos = insert->end;
		progress += add;
	}
	if(start < section->size)
	{
		*size = section->base_size - base_pos - (start - progress);
		data = section->base_pointer;
		return &data[base_pos + start - progress];
	}
	return NULL;
}


size_t marshal_handle_offset_find(MarshalHandleHeader *h, uint section_id, uint8 *position)
{
	MarshalHandleSection *section;
	MarshalMemoryInsertHead *insert;
	size_t offset, base_offset;
	uint8 *data;

	section = &h->sections[section_id];
	if(position >= section->base_pointer && position < section->base_pointer + section->base_size)
	{
		offset = base_offset = position - section->base_pointer;
		for(insert = section->inserts; insert != NULL; insert = insert->next)
		{
			if(insert->start < base_offset)
				offset += insert->size + insert->start - insert->end;
			else
				return offset;
		}
		return offset;
	}
	offset = 0;
	for(insert = section->inserts; insert != NULL; insert = insert->next)
	{
		if(((uint8 *)(&insert[1])) <= position && ((uint8 *)(&insert[1])) + insert->size > position)
			return offset + insert->start + (position - ((uint8 *)(&insert[1])));
		else
			offset += insert->size + insert->start - insert->end;
	}
	return 0;

}

void marshal_handle_compute_header_signature_hash(uint8 *hash, uint8 *data, size_t length)
{
	uint8 pos_a, pos_b, pos_c, old_a, distance = 0;
	size_t i;
	pos_a = hash[0] & 15;
	pos_b = hash[1] & 15;
	pos_c = hash[2] & 15;
	for(i = 0; i < length; i++)
	{
		old_a = pos_a;
		pos_a = hash[pos_b] & 15;
		pos_b = (pos_a + (hash[pos_c] >> 3)) & 15;
		if(pos_a == pos_b)
			pos_b = (pos_b + 1) & 15;
		pos_c = (pos_a + (hash[old_a] >> 1)) & 15;
		data[i] ^= hash[pos_a] ^ hash[pos_b];
		hash[pos_b] ^= hash[pos_c];
		hash[pos_a] = (hash[pos_a] << 7) | (hash[pos_a] >> 1);
		hash[i & 15] ^= i;
	}
}

uint8 *header_signature_pointer = NULL; /* allocate a pointer uniqe to the process and use as seed to signature so that signatures arent the same */

void marshal_handle_compute_header_signature(MarshalHandleHeader *h)
{
	uint8 pos, counter = 0;
	MarshalHandleSection *section;
	MarshalMemoryInsertHead *insert;
	size_t i, base_pos, length, *p;
	uint section_id;
	uint8 *data,*d, *hash;
#ifndef MARSHAL_DEBUG
	if((h->flags & MARSHAL_HF_INVALID_HEADER_SIGNATURE) == 0)
		return;
#else
	uint8 debug_buffer[MARSHAL_HEADER_SIGNATURE_SIZE];
	memcpy(debug_buffer, h->header_signature.bytes, MARSHAL_HEADER_SIGNATURE_SIZE);
#endif
	hash = h->header_signature.bytes;
	if(header_signature_pointer == 0)
		header_signature_pointer = malloc(sizeof * header_signature_pointer);
	memset(hash, 0, MARSHAL_HEADER_SIGNATURE_SIZE);
	memcpy(&hash[MARSHAL_HEADER_SIGNATURE_SIZE - sizeof(void *)], marshal_handle_compute_header_signature, sizeof(&marshal_handle_compute_header_signature)); /* use local pointers as init values so that hashes dont cross process boundaries */
	memcpy(hash, &header_signature_pointer, sizeof(size_t *));
	pos = 0;
	for(section_id = 0; section_id < MARSHAL_BT_END_OF_HEADER; section_id++)
	{
		section = &h->sections[section_id];
		base_pos = 0;
		for(insert = section->inserts; insert != NULL; insert = insert->next)
		{
			length = insert->start - base_pos;
			if(length != 0)
			{
				d = &section->base_pointer[base_pos];
				for(i = 0; i < length; i++)
				{
					hash[pos] ^= d[i];
					pos = (hash[d[i] & 15] + counter++) & 15;
				}
			}
			base_pos = insert->end;
			length = insert->size;
			if(length != 0)
			{
				d = (uint8 *)&insert[1];
				for(i = 0; i < length; i++)
				{
					hash[pos] ^= d[i];
					pos = (hash[d[i] & 15] + counter++) & 15;
				}
			}
		}
		d = &section->base_pointer[base_pos];
		length = section->base_size - base_pos;
		for(i = 0; i < length; i++)
		{
			hash[pos] ^= d[i];
			pos = (hash[d[i] & 15] + counter++) & 15;
		}
	}
#ifdef MARSHAL_DEBUG
	if((h->flags & MARSHAL_HF_INVALID_HEADER_SIGNATURE) == 0)
	{
		for(i = 0; i < MARSHAL_HEADER_SIGNATURE_SIZE && debug_buffer[i] == h->header_signature.bytes[i]; i++);
		if(i < MARSHAL_HEADER_SIGNATURE_SIZE)
		{
			printf("Marshal Error: header signature has changed when it should not have.\n");
		}			
	}
#endif
	h->flags &= ~MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	pos += 0;
}




void marshal_handle_debug_test(MarshalHandleHeader *h)
{
	MarshalMemoryInsertHead *insert;
	for(insert = h->sections[3].inserts; insert != NULL; insert = insert->next)
		printf("insert->next %p\n", insert->next);
}

void marshal_handle_debug_memory_overlap(MarshalHandleHeader *h)
{
	uint i;
	MarshalMemoryInsertHead *insert;
	for(i = 0; i < 4; i++)
	{
		for(insert = h->sections[0].inserts; insert != NULL; insert = insert->next)
			printf("insert->next %p\n", insert->next);
	}
}



uint8 *marshal_handle_add_to_end(MarshalHandleHeader *h, uint section_id, size_t size, size_t max_size)
{
	MarshalHandleSection *section;
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t allocated;
	uint8 *data;
	section = &h->sections[section_id];
	if(section->base_allocated == 0)
	{
		if(section_id == 1)
			allocated = (h->pool_memory.allocated - h->pool_memory.used) >> 1;
		else
			allocated = (h->pool_memory.allocated - h->pool_memory.used) >> 2;
		if(allocated > size)
			max_size = allocated;
		section->base_pointer = marshal_handle_memory_allocate(h, &section->base_allocated, size, max_size);
		if(section->base_pointer == NULL)
			return NULL;
		section->base_size = size;
		section->size = size;
		return section->base_pointer;
	}
	if(section->inserts == NULL && section->base_size + size <= section->base_allocated)
	{
		data = &section->base_pointer[section->base_size];
		section->base_size += size;
		section->size += size;
		return data;
	}
	/*
	for(insert = section->inserts; insert != NULL; insert = insert->next)
	{
		printf("insert->next %p\n", insert->next);
	}*/
	for(p = &section->inserts; *p != NULL; p = &(*p)->next);

	insert = marshal_handle_memory_allocate(h, &allocated, sizeof(MarshalMemoryInsertHead) + size, sizeof(MarshalMemoryInsertHead) + max_size);
	if(insert == NULL)
		return NULL;
	*p = insert;
	insert->next = NULL;
	insert->start = section->base_size;
	insert->end = section->base_size;
	insert->size = size;
	insert->allocated = allocated - sizeof(MarshalMemoryInsertHead);	
	section->size += size;
	return (uint8 *)&insert[1];
}

uint8 *marshal_handle_parse_struct_find(MarshalHandleHeader *h, uint32 content_id)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert;
	MarshalHandleSection *section;
	uint32 id;
	uint8 *data;
	section = &h->sections[MARSHAL_BT_STRUCT];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;
	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				if(MARSHAL_PACK_STRUCT_TYPE_ID_GET(data) == content_id)
					return data;
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			if(MARSHAL_PACK_STRUCT_TYPE_ID_GET(data) == content_id)
				return data;
			add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
			progress += add;
			base_pos += add;
		}
	}
	return NULL;
}


uint8 *marshal_handle_parse_union_find(MarshalHandleHeader *h, uint32 content_id)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert;
	MarshalHandleSection *section;
	uint32 id;
	uint8 *data;
	section = &h->sections[MARSHAL_BT_UNION];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;
	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
				if(id == content_id)
					return data;
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
			if(id == content_id)
				return data;
			add = MARSHAL_PACK_UNION_SIZE_GET(data);
			progress += add;
			base_pos += add;
		}
	}
	return NULL;
}


uint8 *marshal_handle_parse_enum_find(MarshalHandleHeader *h, uint32 content_id)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert;
	MarshalHandleSection *section;
	uint32 id;
	uint8 *data;
	section = &h->sections[content_id & MARSHAL_TYPE_CUSTOM_ID_MASK];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;
	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				if(MARSHAL_PACK_ENUM_TYPE_ID_GET(data) == content_id)
					return data;
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			if(MARSHAL_PACK_ENUM_TYPE_ID_GET(data) == content_id)
				return data;
			add = MARSHAL_PACK_ENUM_SIZE_GET(data);
			progress += add;
			base_pos += add;
		}
	}
	return NULL;
}

uint8 *marshal_handle_parse_allocation_find(MarshalHandleHeader *h, uint32 content_id)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert;
	MarshalHandleSection *section;
	uint32 id;
	uint8 *data;
	section = &h->sections[MARSHAL_BT_ALLOCATION];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;


	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				if(MARSHAL_PACK_ALLOCATION_ID_GET(data) == content_id)
					return data;
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			if(MARSHAL_PACK_ALLOCATION_ID_GET(data) == content_id)
				return data;
			add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
			progress += add;
			base_pos += add;
		}
	}
	return NULL;
}

uint8 *marshal_handle_parse_allocation_find_typed(MarshalHandleHeader *h, uint32 content_id, MarshalTypeID type)
{
	MarshalTypeID allocation_type;
	uint8 *data;
	data = marshal_handle_parse_allocation_find(h, content_id);
	if(data != NULL)
	{
		allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(data);
		if(!MARSHAL_TYPE_IS_VALID_ALLOCATION_TYPE(allocation_type))
			return NULL;
		if(type >= MARSHAL_TYPE_CUSTOM_ID_START)
		{
			if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT)
			{
				if(allocation_type == type)
					return data;
			}else if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION &&
				marshal_union_match_test(h, type, allocation_type))
					return data;
		}else
			if((allocation_type < MARSHAL_TYPE_END_OF_NUMBERS && type == MARSHAL_TYPE_POINTER_NUMBER) ||
				(allocation_type == MARSHAL_TYPE_TEXT && type == MARSHAL_TYPE_POINTER_TEXT))
				return data;
		return NULL;
	}
	return data;
}

uint8 *marshal_handle_parse_find(MarshalHandleHeader *h, uint section_id, uint32 content_id)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert;
	MarshalHandleSection *section;
	uint32 id;
	uint8 *data;
	section = &h->sections[section_id];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;


	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				switch(section_id)
				{
					case MARSHAL_BT_STRUCT :
						id = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_UNION:
						id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_ENUM_ORDERD :
						id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_ENUM_UNORDERD :
						id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_ALLOCATION :
						id = MARSHAL_PACK_ALLOCATION_ID_GET(data);
					break;
				}
				if(id == content_id)
					return data;
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			switch(section_id)
			{
				case MARSHAL_BT_STRUCT :
					id = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
					add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
					break;
				case MARSHAL_BT_UNION :
					id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
					add = MARSHAL_PACK_UNION_SIZE_GET(data);
				break;
				case MARSHAL_BT_ENUM_ORDERD :
					id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					add = MARSHAL_PACK_ENUM_SIZE_GET(data);
				break;
				case MARSHAL_BT_ENUM_UNORDERD :
					id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					add = MARSHAL_PACK_ENUM_SIZE_GET(data);
				break;
				case MARSHAL_BT_ALLOCATION :
					id = MARSHAL_PACK_ALLOCATION_ID_GET(data);
					add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
				break;
			}
			if(id == content_id)
				return data;
			progress += add;
			base_pos += add;
		}
	}
	return NULL;
}


boolean marshal_handle_parse_erase(MarshalHandleHeader *h, uint section_id, uint32 content_id)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p, insert_copy;
	size_t base_pos, progress, add, next_insert, size;
	MarshalHandleSection *section;
	uint32 id;
	uint8 *data;
	section = &h->sections[section_id];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				switch(section_id)
				{
					case MARSHAL_BT_STRUCT :
						id = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_UNION :
						id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_ENUM_ORDERD :
						id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_ENUM_UNORDERD :
						id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					break;
					case MARSHAL_BT_ALLOCATION :
						id = MARSHAL_PACK_ALLOCATION_ID_GET(data);
					break;
				}
				if(id == content_id)
				{
					section->size -= insert->size;
					if(insert->start == insert->end)
					{
						*p = insert->next;
						marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead));
						return TRUE;
					}else if(insert->next != NULL && ((MarshalMemoryInsertHead *)insert->next)->start == insert->end)
					{
						((MarshalMemoryInsertHead *)insert->next)->start = insert->start;
						*p = insert->next;
						marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead));
						return TRUE;
					}else if(p != &section->inserts && ((MarshalMemoryInsertHead *)*p)->end == insert->start)
					{
						((MarshalMemoryInsertHead *)*p)->end = insert->end;
						*p = insert->next;
						marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead));
						return TRUE;
					}else
					{
						if(insert->size > (1 << 16))
						{
							insert_copy = *insert;
							if(marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead))) /* if the memory we are freeing is too big atempt to free it */
							{
								*p = insert = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
								*insert = insert_copy;
							}								
						}
						insert->size = 0;
						return TRUE;
					}
				}
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			switch(section_id)
			{
				case MARSHAL_BT_STRUCT :
					id = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
					add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
				break;
				case MARSHAL_BT_UNION :
					id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
					add = MARSHAL_PACK_UNION_SIZE_GET(data);
				break;
				case MARSHAL_BT_ENUM_ORDERD :
					id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					add = MARSHAL_PACK_ENUM_SIZE_GET(data);
				break;
				case MARSHAL_BT_ENUM_UNORDERD :
					id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
					add = MARSHAL_PACK_ENUM_SIZE_GET(data);
				break;
				case MARSHAL_BT_ALLOCATION :
					id = MARSHAL_PACK_ALLOCATION_ID_GET(data);
					add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
				break;
			}
			if(id == content_id)
			{
				section->size -= add;
				if(insert == NULL)
				{
					if(base_pos + add == section->base_size)
					{
						section->base_size = base_pos;
						return TRUE;
					}else if(p != &section->inserts && ((MarshalMemoryInsertHead *)p)->end == base_pos)
					{
						((MarshalMemoryInsertHead *)p)->end = base_pos + add;
						return TRUE;
					}else if(base_pos + add + 1024 > section->base_size)
					{
						if(add > section->base_size - (base_pos + add))
							memcpy(data, &data[add], section->base_size - (base_pos + add));
						else
							memmove(data, &data[add], section->base_size - (base_pos + add));
						section->base_size -= add;
						return TRUE;
					}else
					{
						*p = insert = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
						insert->next = NULL;
						insert->start = base_pos;
						insert->end = base_pos + add;
						insert->size = 0;
						insert->allocated = size - sizeof(MarshalMemoryInsertHead);
						return TRUE;
					}
				}else
				{
					if(p != &section->inserts && ((MarshalMemoryInsertHead *)p)->end == base_pos)
					{
						((MarshalMemoryInsertHead *)p)->end = base_pos + add;
						return TRUE;
					}else if(insert->start == base_pos + add)
					{
						insert->start = base_pos;
						return TRUE;
					}else
					{
						*p = insert_new = marshal_handle_memory_allocate(h, &insert->allocated, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
						insert_new->next = insert;
						insert_new->start = base_pos;
						insert_new->end = base_pos + add;
						insert_new->size = 0;
						insert_new->allocated -= sizeof(MarshalMemoryInsertHead);
						return TRUE;
					}
				}

			}
			progress += add;
			base_pos += add;
		}
	}
	return FALSE;
}



void marshal_handle_parse_erase_all(MarshalHandleHeader *h, uint section_id, MarshalParseFuncOutput (*test)(uint8 *data, size_t *add, void *user), void *user)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p, insert_copy;
	size_t base_pos, progress, add, next_insert, size;
	MarshalHandleSection *section;
	MarshalParseFuncOutput output;
	uint32 id;
	uint8 *data;
	section = &h->sections[section_id];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				output = test(data, &add, user);
				if(output & 2)
				{
					section->size -= insert->size;
					if(insert->start == insert->end)
					{
						*p = insert->next;
						marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead));
					}else if(insert->next != NULL && ((MarshalMemoryInsertHead *)insert->next)->start == insert->end)
					{
						((MarshalMemoryInsertHead *)insert->next)->start = insert->start;
						*p = insert->next;
						marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead));
					}else if(p != &section->inserts && ((MarshalMemoryInsertHead *)*p)->end == insert->start)
					{
						((MarshalMemoryInsertHead *)*p)->end = insert->end;
						*p = insert->next;
						marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead));
					}else
					{
						if(insert->size > (1 << 16))
						{
							insert_copy = *insert;
							if(marshal_handle_memory_free(h, (uint8 *)insert, insert->allocated + sizeof(MarshalMemoryInsertHead))) /* if the memory we are freeing is too big atempt to free it */
							{
								*p = insert = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
								*insert = insert_copy;
							}								
						}
						insert->size = 0;
					}
				}else
					progress += insert->size;
				if(output & 1)
					return;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			output = test(data, &add, user);
			if(output & 2)
			{
				section->size -= add;
				if(insert == NULL)
				{
					if(base_pos + add == section->base_size)
					{
						section->base_size = base_pos;
					}else if(p != &section->inserts && ((MarshalMemoryInsertHead *)p)->end == base_pos)
					{
						((MarshalMemoryInsertHead *)p)->end = base_pos + add;
					}else if(base_pos + add + 1024 > section->base_size)
					{
						if(add > section->base_size - (base_pos + add))
							memcpy(data, &data[add], section->base_size - (base_pos + add));
						else
							memmove(data, &data[add], section->base_size - (base_pos + add));
						section->base_size -= add;
					}else
					{
						*p = insert = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
						insert->next = NULL;
						insert->start = base_pos;
						insert->end = base_pos + add;
						insert->size = 0;
						insert->allocated = size - sizeof(MarshalMemoryInsertHead);
					}
				}else
				{
					if(p != &section->inserts && ((MarshalMemoryInsertHead *)p)->end == base_pos)
					{
						((MarshalMemoryInsertHead *)p)->end = base_pos + add;
					}else if(insert->start == base_pos + add)
					{
						insert->start = base_pos;
					}else
					{
						*p = insert_new = marshal_handle_memory_allocate(h, &insert->allocated, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
						insert_new->next = insert;
						insert_new->start = base_pos;
						insert_new->end = base_pos + add;
						insert_new->size = 0;
						insert_new->allocated -= sizeof(MarshalMemoryInsertHead);
					}
				}

				add = 0;
			}
			if(output & 1)
				return;
			progress += add;
			base_pos += add;
		}
	}
}

void marshal_handle_parse_shrink_all(MarshalHandleHeader *h, uint section_id, MarshalParseFuncOutput (*test)(uint8 *data, size_t *add, size_t *new_size, void *user), void *user)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert, size, new_size;
	MarshalHandleSection *section;
	MarshalParseFuncOutput output;
	uint32 id;
	uint8 *data;
	section = &h->sections[section_id];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				output = test(data, &add, &new_size, user);
				if(output & 2)
				{
					section->size -= add - new_size;
					insert->size = new_size;
				}
				if(output & 1)
					return;
				progress += insert->size;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			output = test(data, &add, &new_size, user);
			if(output & 2)
			{
				section->size -= add - new_size;
				if(insert == NULL)
				{
					if(base_pos + add == section->base_size)
					{
						section->base_size = base_pos + new_size;
					}else if(base_pos + add + 1024 > section->base_size)
					{
						memmove(&data[new_size], &data[add], section->base_size - (base_pos + add));
						section->base_size -= add - new_size;
					}else
					{
						*p = insert = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
						insert->next = NULL;
						insert->start = base_pos + new_size;
						insert->end = base_pos + add;
						insert->size = 0;
						insert->allocated = size - sizeof(MarshalMemoryInsertHead);
					}
				}else
				{
					if(insert->start == base_pos + add)
					{
						insert->start = base_pos + new_size;
					}else
					{
						*p = insert_new = marshal_handle_memory_allocate(h, &insert->allocated, sizeof(MarshalMemoryInsertHead), sizeof(MarshalMemoryInsertHead));
						insert_new->next = insert;
						insert_new->start = base_pos + new_size;
						insert_new->end = base_pos + add;
						insert_new->size = 0;
						insert_new->allocated -= sizeof(MarshalMemoryInsertHead);
					}
				}
				add = new_size;
			}
			if(output & 1)
				return;
			progress += add;
			base_pos += add;
		}
	}
}

void marshal_handle_parse_grow_all(MarshalHandleHeader *h, uint section_id, 
								   MarshalParseFuncOutput (*test_func)(uint8 *data, size_t *add, size_t *new_size, void *user),
								   void (*write_func)(uint8 *old_data, uint8 *new_data, void *user), void *user)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, next_insert, size, new_size;
	MarshalHandleSection *section;
	MarshalParseFuncOutput output;
	uint32 id;
	uint8 *data;
	section = &h->sections[section_id];
	progress = 0;
	base_pos = 0;
	p = &section->inserts;
	insert = section->inserts;
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < section->size)
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				data = (uint8 *)&insert[1];
				output = test_func(data, &add, &new_size, user);
				if(output & 2)
				{
					if(insert->allocated >= new_size)
					{						
						insert->size = new_size;
						write_func((uint8 *)&insert[1], (uint8 *)&insert[1], user);
					}else
					{
						*p = insert_new = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead) + new_size, sizeof(MarshalMemoryInsertHead) + (new_size << 1));
						memcpy(insert_new, insert, sizeof(MarshalMemoryInsertHead));
						write_func((uint8 *)&insert[1], (uint8 *)&insert_new[1], user);
						insert_new->size = new_size;
						insert_new->allocated = size - sizeof(MarshalMemoryInsertHead);

						insert = insert_new;
					}
					section->size += new_size - add;
					progress += new_size;
				}else
					progress += insert->size;
				if(output & 1)
					return;
			}
			base_pos = insert->end;
			p = &insert->next;
			insert = insert->next;
			if(insert == NULL)
				next_insert = ~0;
			else
				next_insert = insert->start;
		}else
		{
			data = &section->base_pointer[base_pos];
			output = test_func(data, &add, &new_size, user);
			if(output & 2)
			{
				size_t base_step = new_size;
				section->size += new_size - add;
				if(insert == NULL)
				{
					if(base_pos + add == section->base_size && base_pos + new_size <= section->base_allocated)
					{						
						write_func(data, data, user);
						section->base_size = base_pos + new_size;
					}else if(base_pos + add + 1024 > section->base_size && section->base_allocated >= section->size)
					{
						memmove(&data[new_size], &data[add], section->base_size - (base_pos + add));
						write_func(data, data, user);
						section->base_size += new_size - add;
					}else
					{
						*p = insert_new = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead) + new_size, sizeof(MarshalMemoryInsertHead) + (new_size << 1));
						insert_new->next = NULL;
						insert_new->start = base_pos;
						insert_new->end = base_pos + add;
						insert_new->size = new_size;
						insert_new->allocated = size - sizeof(MarshalMemoryInsertHead);
						write_func(data, (uint8 *)&insert_new[1], user);
						p = &insert_new->next;
						base_step = add;
					}
				}else
				{
					if(insert->start == base_pos + add && insert->end - insert->start >= new_size - add)
					{
						insert->start = base_pos + new_size; // if there is enough empty space in the base move the next insert start forward.
						write_func(data, data, user);
					}else if(base_pos + add == section->base_size && insert->start == section->base_size && insert->end == section->base_size && new_size <= section->base_allocated - base_pos)
					{
						write_func(data, data, user); // if we are the end of the base allocation, and there is space on the base allocation, move all inserts forward.
						section->base_size = base_pos + new_size;
						insert->start += new_size - add;
						insert->end += new_size - add;
						for(insert_new = insert->next; insert_new != NULL; insert_new = insert_new->next)
						{
							insert_new->start += new_size - add;
							insert_new->end += new_size - add;
						}
					}else
					{
						*p = insert_new = marshal_handle_memory_allocate(h, &size, sizeof(MarshalMemoryInsertHead) + new_size, sizeof(MarshalMemoryInsertHead) + (new_size << 1));
						insert_new->next = insert;
						insert_new->start = base_pos;
						insert_new->end = base_pos + add;
						insert_new->size = new_size;
						insert_new->allocated = size - sizeof(MarshalMemoryInsertHead);
						write_func(data, (uint8 *)&insert_new[1], user);
						p = &insert_new->next;
						base_step = add;
					}
				}
				if(output & 1)
					return;
				progress += new_size;
				base_pos += base_step;
				continue;
			}
			if(output & 1)
				return;
			progress += add;
			base_pos += add;
		}
	}
}
