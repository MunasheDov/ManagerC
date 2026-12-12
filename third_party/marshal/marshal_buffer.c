
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRECATED

MarshalHandleHeader *marshal_handle_create_empty(size_t expected_size)
{
	MarshalHandleHeader *h;
	h = malloc((sizeof *h) + expected_size);
	h->sections[0] = NULL;
	h->sections[1] = NULL;
	h->base_pointer[0] = NULL;
	h->base_pointer[1] = NULL;
	h->base_size[0] = 0;
	h->base_size[1] = 0;
	h->base_allocated[0] = 0;
	h->base_allocated[1] = 0;
	h->size[0] = 0;
	h->size[1] = 0;
	h->divided = TRUE;
	h->expndable = TRUE;
	h->pool_memory.allocated = expected_size;
	h->pool_memory.next = NULL;
	h->pool_memory.used = 0;
	return h;
}

MarshalHandleHeader *marshal_handle_create_static(MarshalHandleHeader *stack_handle, uint8 *data, size_t size, boolean verify)
{
	MarshalHandleHeader *h;
	h = stack_handle;
	if(verify)
	{
		if(marshal_verify(data, size, &h->size[1]))
			return NULL;
	}else
		h->size[1] = marshal_find_division(data, size);
	h->sections[0] = NULL;
	h->sections[1] = NULL;
	h->base_pointer[0] = data;
	h->base_pointer[1] = NULL;
	h->base_size[0] = size;
	h->base_size[1] = 0;
	h->size[0] = size;
	h->divided = FALSE;
	h->expndable = FALSE;
	h->pool_memory.allocated = size;
	h->pool_memory.next = NULL;
	h->pool_memory.used = 0;
	return h;
}


void marshal_handle_write_buffer(MarshalHandleHeader *h, uint8 *data)
{
	MarshalMemoryInsertHead *insert;
	size_t base_pos = 0, progress = 0, add;
	uint section;
	for(section = 0; section < 2; section++)
	{
		base_pos = 0;
		for(insert = h->sections[section]; insert != NULL; insert = insert->next)
		{
			add = insert->start - base_pos; // gap
			if(add > 0)
			{
				memcpy(&data[progress], &h->base_pointer[section][base_pos], add);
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
		if(base_pos < h->base_size[section])
		{
			add = h->base_size[section] - base_pos;
			memcpy(&data[progress], &h->base_pointer[section][base_pos], add);
			progress += add;
		}
		if(!h->divided)
			return;
	}
}

boolean marshal_handle_write_function(MarshalHandleHeader *h, boolean (*func)(uint8 *data, size_t progress, size_t size, void *user), void *user)
{
	MarshalMemoryInsertHead *insert;
	size_t base_pos = 0, progress = 0, add;
	uint section;
	for(section = 0; section < 2; section++)
	{
		base_pos = 0;
		for(insert = h->sections[section]; insert != NULL; insert = insert->next)
		{
			add = insert->start - base_pos; // gap
			if(add > 0)
			{
				if(!func(&h->base_pointer[section][base_pos], progress, add, user))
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
		if(base_pos < h->base_size[section])
		{
			add = h->base_size[section] - base_pos;
			if(!func(&h->base_pointer[section][base_pos], progress, add, user))
				return FALSE;
			progress += add;
		}
		if(!h->divided)
			return TRUE;
	}
	return TRUE;
}

boolean marshal_handle_write_to_file_func(uint8 *data, size_t progress, size_t size, void *user)
{
	return size == fwrite(data, 1, size, user);
}

boolean marshal_handle_write_to_file(MarshalHandleHeader *h, char *file_name)
{
	FILE *f;
	f = fopen(file_name, "wb");
	if(f == NULL)
		return FALSE;
	return marshal_handle_write_function(h, marshal_handle_write_to_file_func, f);
}

boolean marshal_print_serialized_func(uint8 *data, size_t progress, size_t size, void *user)
{
	printf("pointer %p\n", data);
	f_print_raw(data, size);
	return TRUE;
}

void marshal_print_serialized(MarshalHandleHeader *h)
{
	marshal_handle_write_function(h, marshal_print_serialized_func, NULL);
}

size_t marshal_handle_write_buffer_size(MarshalHandleHeader *h)
{
	if(h->divided)
		return h->size[0] + h->size[1];
	else
		return h->size[0];
}


void marshal_handle_free(MarshalHandleHeader *h)
{
	MarshalPoolHeader *pool, *next;
#ifdef MARSHAL_DEBUG
	if(!h->expndable)
	{
		printf("Marshal Error: Trying to free non expandable handle\n");
	}
#endif
	for(pool = h->pool_memory.next; pool != NULL; pool = next)
	{
		next = pool->next;
		free(pool);
	}
	free(h);
}

void *marshal_handle_memory_allocate(MarshalHandleHeader *h, size_t size)
{
	MarshalPoolHeader *pool;
	uint8 *pos;
	size_t allocation, allocation_count = 0;
	pool = &h->pool_memory;
	while(TRUE)
	{
		if(pool->allocated - pool->used > size)
		{
			pos = &pool[1];
			pos = &pos[pool->used];
			size += sizeof(uint64) - 1;
			size &= ~7;
			pool->used += size;
			return pos;
		}
		if(pool->next == NULL)
		{
			allocation = 4096 << allocation_count;
			if((size << 1) > allocation)
				allocation = size + sizeof(MarshalPoolHeader);
			allocation = ((allocation >> 12) + 1) << 12;
			pool->next = malloc(allocation);
			pool = pool->next;
			pool->allocated = allocation - sizeof(MarshalPoolHeader);
			pool->next = NULL;
			size += sizeof(uint64) - 1;
			size &= ~7;
			pool->used = size;
			return &pool[1]; 
		}
		allocation_count++;
		pool = pool->next;
	}
}

void marshal_handle_memory_free(MarshalHandleHeader *h, uint8 *pointer, size_t size)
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
			return;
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
			return;
		}
		prev = &pool->next;
		pool = pool->next;
		if((uint8 *)(&pool[1]) == pointer && ((size == pool->used && size >= (1 << 20)) || pool->used == 0x80000000))
		{
			*prev = pool->next;
			free(pool);
			return;
		}
	}	
}


int marshal_handle_read_buffer(MarshalHandleHeader *h, uint8 *data, size_t size, boolean verify)
{
	size_t sizes[2], rest;
	if(verify)
	{
		if(marshal_verify(data, size, &h->size[0]))
			return FALSE;
	}else
		h->size[0] = marshal_find_division(data, size);
	
	h->size[1] = size - h->size[0];
	if(h->pool_memory.allocated > size)
	{
		rest = h->pool_memory.allocated - size;
		sizes[0] = h->size[0] + (rest >> 2);
		sizes[1] = h->size[1] + (rest >> 2);
	}else
	{
		if(h->pool_memory.allocated > h->size[0])
		{
			sizes[0] = h->pool_memory.allocated;
			sizes[1] = h->size[1] << 2;
		}else
		{
			if(h->pool_memory.allocated > h->size[1])
				sizes[1] = h->pool_memory.allocated;
			else
				sizes[1] = h->size[1] << 2;
			sizes[0] = h->size[0] << 2;
		}
	}	
	h->base_pointer[0] = marshal_handle_memory_allocate(h, sizes[0]);
	memcpy(h->base_pointer[0], data, h->size[0]);
	h->base_allocated[0] = sizes[0];
	h->base_size[0] = h->size[0];
	h->base_pointer[1] = marshal_handle_memory_allocate(h, sizes[1]);
	memcpy(h->base_pointer[1], &data[h->size[0]], h->size[1]);
	h->base_allocated[1] = sizes[1];
	h->base_size[1] = h->size[1];
	h->divided = TRUE;
	return h->base_pointer[0];
}


uint8 *marshal_handle_pointer_get(MarshalHandleHeader *h, size_t max_size)
{
	MarshalMemoryInsertHead *base;
	if(h->sections[0] != NULL)
	{
		printf("Marshal Error: Handle already initialized\n");
		return NULL;
	}
	base = (MarshalMemoryInsertHead *)marshal_handle_memory_allocate(h, max_size);
	
	if(h->pool_memory.allocated > max_size)
		max_size += (h->pool_memory.allocated - max_size) >> 1;

	h->base_pointer[0] = marshal_handle_memory_allocate(h,  max_size);
	h->base_allocated[0] = max_size;
	h->base_size[0] = 0;
	h->base_pointer[1] = 0;
	h->base_allocated[1] = 0;
	h->base_size[1] = 0;
	h->divided = FALSE;
	return h->base_pointer[0];
}

int marshal_handle_pointer_return(MarshalHandleHeader *h, size_t final_size, boolean verify)
{
	if(verify)
	{
		if(marshal_verify(h->base_pointer[0], final_size, &h->size[1]))
			return FALSE;
	}else
		h->size[1] = marshal_find_division(h->base_pointer[0], final_size);	
	h->base_size[0] = h->size[0] = final_size;
	return TRUE;
}



uint8 *marshal_handle_find(MarshalHandleHeader *h, size_t start, size_t *size)
{
	MarshalMemoryInsertHead *insert;
	size_t base_pos, progress, add;
	uint8 *data;
	uint section = 0;
	progress = 0;
	base_pos = 0;

	if(start >= h->size[0])
	{
		start -= h->size[0];
		section = 1;
	}

	for(insert = h->sections[section]; insert != NULL; insert = insert->next)
	{
		add = insert->start - base_pos; // gap
		if(start >= progress && start < progress + add)
		{
			*size = insert->start - base_pos + start - progress;
			data = h->base_pointer[section];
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
	if(start < h->size[section])
	{
		*size = h->base_size[section] - base_pos - (start - progress);
		data = h->base_pointer[section];
		return &data[base_pos + start - progress];
	}
	return NULL;
}

/*

uint8 *marshal_handle_parse(MarshalHandleHeader *h, uint section, size_t *out_offset, size_t (*test_func)(uint8 *buffer, void *user), void *user)
{
	MarshalMemoryInsertHead *insert, *base;
	size_t base_pos, progress, add;
	uint8 *data;
	progress = 0;
	base_pos = 0;
	base = h->sections[section];
	insert = base->next;
	if(insert != NULL)
	{
		while(progress < h->size[section])
		{
			if(insert->start == base_pos)
			{
				if(insert->size != 0)
				{
					if(test_func(&((uint8 *)&base[1])[base_pos], user) == 0)
					{
						*out_offset = progress;
						return &((uint8 *)&base[1])[base_pos];
					}
					progress += insert->size;
				}
				base_pos = insert->end;
				insert = insert->next;
				if(insert == NULL)
					break;
			}else
			{
				add = test_func(&((uint8 *)&base[1])[base_pos], user);
				if(add == 0)
				{
					*out_offset = progress;
					return &((uint8 *)&base[1])[base_pos];
				}
				progress += add;
				base_pos += add;
			}
		}
	}
	while(progress < h->size[section])
	{
		add = test_func(&((uint8 *)&base[1])[base_pos], user);
		if(add == 0)
		{
			*out_offset = progress;
			return &((uint8 *)&base[1])[base_pos];
		}
		progress += add;
		base_pos += add;
	}
	return NULL;
}
*/

uint8 *marshal_handle_parse2(MarshalHandleHeader *h, uint section, size_t parse_start, 
							 MarshalParseFuncCommand (*test_func)(uint8 *buffer, size_t *size, size_t *new_size, void *user), 
							 size_t (*write_func)(uint8 *buffer, void *user), void *user)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, new_size, next_insert;
	MarshalParseFuncCommand command;
	progress = 0;
	base_pos = 0;
	if(h->base_pointer[0] == NULL)
	{
		if(test_func(NULL, &add, &new_size, user) == MARSHAL_PFC_INSERT_AFTER)
		{
			progress = h->pool_memory.allocated / 4;
			if(progress > (1 << 10))
				progress = (1 << 10);
			if(progress < new_size)
				progress = new_size;
			h->base_pointer[0] = marshal_handle_memory_allocate(h, progress);
			h->base_allocated[0] = progress;
			h->size[section] = h->base_size[section] = write_func(h->base_pointer[0], user);
			return h->base_pointer[0];
		}
		return NULL;
	}
	p = &h->sections[section];
	insert = h->sections[section];
	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < h->size[section])
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				command = test_func(&insert[1], &add, &new_size, user);
				switch(command & 7)
				{
					case MARSHAL_PFC_KEEP_GOING :	
						if(command & ~7)
							return &insert[1];
					break;
					case MARSHAL_PFC_FREE :
						if(insert->start == insert->end)
							*p = insert->next;
						else
							insert->size = 0;
						h->size[section] -= add;
						add = 0;
						if(command & ~7)
							return NULL;
					break;
					case MARSHAL_PFC_INSERT_BEFORE :
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
						insert_new->allocated = new_size;
						insert_new->size = write_func(&insert_new[1], user);
						insert_new->next = insert;
						insert_new->start = insert_new->end = insert->start;
						*p = insert_new;
						h->size[section] -= new_size;
						if(command & ~7)
							return &insert_new[1];
						progress += new_size; 
					break;
					case MARSHAL_PFC_INSERT_AFTER :
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
						insert_new->allocated = new_size;
						insert_new->size = write_func(&insert_new[1], user);
						insert_new->next = insert->next;
						insert->next = insert_new;
						insert_new->start = insert_new->end = insert->end;
						if(command & ~7)
							return &insert_new[1];
					break;
					case MARSHAL_PFC_EXTEND :
						if(new_size > insert->allocated)
						{
							insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
							memcpy(insert_new, insert, (sizeof *insert) + insert->size);
							write_func(&insert_new[1], user);
							insert_new->allocated = new_size;
							*p = insert_new;						
							if(command & ~7)
								return &insert_new[1];
							insert = insert_new;
						}else
						{
							insert->size = new_size;
							if(command & ~7)	
								return &insert[1];
						}
					break;
					case MARSHAL_PFC_SHRINK :
						insert->size = add;						
						if(command & ~7)
							return &insert[1];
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
			command = test_func(&h->base_pointer[section][base_pos], &add, &new_size, user);
			switch(command & 7)
			{
				case MARSHAL_PFC_KEEP_GOING :
				if(command & ~7)
					return &h->base_pointer[section][base_pos];
				break;
				case MARSHAL_PFC_FREE :
					if(base_pos + add == h->base_size[section] && next_insert == ~0)
					{
						h->base_size[section] -= add;
						if(command & ~7)
							return NULL;
					}else
					{
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new));
						insert_new->size = insert_new->allocated = 0;
						insert_new->next = insert;
						insert_new->start = base_pos;
						insert_new->end = base_pos + add;
						*p = insert_new;
						if(command & ~7)
							return &insert_new[1];
					}
				break;
				case MARSHAL_PFC_INSERT_BEFORE :
					insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) * new_size);
					insert_new->allocated = new_size;
					insert_new->size = write_func(&insert_new[1], user);
					insert_new->next = insert;
					insert_new->start = base_pos;
					insert_new->end = base_pos;
					*p = insert_new;
					if(command & ~7)
						return &insert_new[1];
				break;
				case MARSHAL_PFC_INSERT_AFTER :
					insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) * new_size);
					insert_new->allocated = new_size;
					insert_new->size = write_func(&insert_new[1], user);
					insert_new->next = insert;
					insert_new->start = base_pos + add;
					insert_new->end = base_pos + add;
					*p = insert_new;
					if(command & ~7)
						return &insert_new[1];
				break;
				case MARSHAL_PFC_EXTEND :
					if(progress + add == h->size[section] && base_pos + new_size <= h->base_allocated[section])
					{
						h->size[section] += new_size - add;
						write_func(&h->base_pointer[section][base_pos], user);
						h->base_size[section] += new_size - add;	
						if(command & ~7)
							return &h->base_pointer[section][base_pos];
					}else
					{
						h->size[section] += new_size - add;
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + add);
						memcpy(insert_new, insert, (sizeof *insert) + insert->size);
						write_func(&insert_new[1], user);
						insert_new->allocated = add;
						*p = insert_new;	
						if(command & ~7)
							return &insert_new[1];
					}
					add = new_size;
				break;
				case MARSHAL_PFC_SHRINK :
					if(progress + add == h->size[section])
					{
						h->size[section] -= add - new_size;
						h->base_size[section] -= add - new_size;
					}else
					{
						h->size[section] -= add - new_size;
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new));
						insert_new->allocated = 0;
						insert_new->start = base_pos + new_size;
						insert_new->end = base_pos + add;
						insert_new->size = 0;
						*p = insert_new;
					}	
					if(command & ~7)
						return &h->base_pointer[section][base_pos];
					add = new_size;
				break;
			}
			progress += add;
			base_pos += add;
		}
	}
	command = test_func(NULL, &add, &new_size, user);
	if(command == MARSHAL_PFC_INSERT_AFTER)
	{
		if(base_pos + new_size <= h->base_allocated[section])
		{
			h->size[section] += new_size;
			write_func(&h->base_pointer[section][base_pos], user);
			h->base_size[section] += new_size;		
			if(command & ~7)
				return &h->base_pointer[section][base_pos];
		}else
		{
			insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
			add = write_func(&insert_new[1], user);
			insert_new->start = base_pos;
			insert_new->end = base_pos;
			insert_new->next = NULL;
			insert_new->size = add;
			h->size[section] += add;
			insert_new->allocated = new_size;
			*p = insert_new;	
			if(command & ~7)
				return &insert_new[1];
		}
	}
	return NULL;
}


uint8 *marshal_handle_parse3(MarshalHandleHeader *h, uint section, size_t parse_start, MarshaParseParams *params, void *user)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, new_size, next_insert;
	MarshalParseFuncCommand command;
	uint type;
	progress = 0;
	base_pos = 0;
	if(section && !h->divided)
	{
		parse_start += h->size[1];
		section = 0; // optimize
	}
	if(h->base_pointer[section] == NULL)
	{
		if(params->test_func[MARSHAL_BT_END_OF_RECORD] != NULL)
		{
			command = params->test_func[MARSHAL_BT_END_OF_RECORD](NULL, params, 0, &new_size, user) & 7;
			if(command == MARSHAL_PFC_INSERT_BEFORE || command == MARSHAL_PFC_INSERT_AFTER)
			{
				progress = h->pool_memory.allocated / 4;
				if(progress > (1 << 10))
					progress = (1 << 10);
				if(progress < new_size)
					progress = new_size;
				h->base_pointer[section] = marshal_handle_memory_allocate(h, progress);
				h->base_allocated[section] = progress;
				h->size[section] = h->base_size[section] = params->write_func(h->base_pointer[section], NULL, user);
				return h->base_pointer[section];
			}
		}
		return NULL;
	}
	p = &h->sections[section];
	insert = h->sections[section];
	if(parse_start)
	{
		while(TRUE)
		{
			if(insert == NULL)
			{
				base_pos += parse_start - progress;
				break;
			}
			add = insert->start - base_pos; // gap
			if(progress + add > parse_start)
			{
				base_pos += parse_start - progress;
				break;
			}
			base_pos += add;
			progress += add;
			add = insert->size; // gap
			if(progress + add > parse_start)
				break;
			base_pos = insert->end;
			progress += add;
			insert = insert->next;
		}
		progress = parse_start;
	}

	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < h->size[section])
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{
				add = marshal_block_size(&insert[1]);
				type = marshal_control_type(&insert[1]);
				if(params->test_func[type] != NULL)
				{

					command = params->test_func[type](&insert[1], params, add, &new_size, user);
					switch(command & 7)
					{
						case MARSHAL_PFC_KEEP_GOING :	
							if(command & ~7)
								return &insert[1];
						break;
						case MARSHAL_PFC_FREE :
							if(insert->start == insert->end)
								*p = insert->next;
							else
								insert->size = 0;
							h->size[section] -= add;
							if(!h->divided && progress < h->size[1])
								h->size[1] -= add;
							add = 0;
							if(command & ~7)
								return NULL;
						break;
						case MARSHAL_PFC_INSERT_BEFORE :
							insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
							insert_new->allocated = new_size;
							insert_new->size = params->write_func(&insert_new[1], NULL, user);
							if(!h->divided && progress < h->size[1])
								h->size[1] -= insert_new->size;
							insert_new->next = insert;
							insert_new->start = insert_new->end = insert->start;
							*p = insert_new;
							h->size[section] -= new_size;
							if(command & ~7)
								return &insert_new[1];
							progress += new_size; 
						break;
						case MARSHAL_PFC_INSERT_AFTER :
							insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
							insert_new->allocated = new_size;
							insert_new->size = params->write_func(&insert_new[1], NULL, user);
							if(!h->divided && progress < h->size[1])
								h->size[1] -= insert_new->size;
							insert_new->next = insert->next;
							insert->next = insert_new;
							insert_new->start = insert_new->end = insert->end;
							if(command & ~7)
								return &insert_new[1];
						break;
						case MARSHAL_PFC_EXTEND :
							if(new_size > insert->allocated)
							{
								insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
								memcpy(insert_new, insert, (sizeof *insert) + insert->size);
								add = params->write_func(&insert_new[1], &insert[1], user);
								if(!h->divided && progress < h->size[1])
									h->size[1] += add - insert_new->size;
								insert_new->allocated = new_size;
								insert_new->size = add;
								*p = insert_new;						
								if(command & ~7)
									return &insert_new[1];
								insert = insert_new;
							}else
							{								
								add = params->write_func(&insert[1], &insert[1], user);
								if(!h->divided && progress < h->size[1])
									h->size[1] += add - insert->size;
								insert->size = add;
								if(command & ~7)	
									return &insert[1];
							}
						break;
						case MARSHAL_PFC_SHRINK :
							if(!h->divided && progress < h->size[1])
								h->size[1] -= add - new_size;
							insert->size = new_size;						
							if(command & ~7)
								return &insert[1];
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
			add = marshal_block_size(&h->base_pointer[section][base_pos]);
			type = marshal_control_type(&h->base_pointer[section][base_pos]);
			if(params->test_func[type] != NULL)
			{

				command = params->test_func[type](&h->base_pointer[section][base_pos], params, add, &new_size, user);
				switch(command & 7)
				{
					case MARSHAL_PFC_KEEP_GOING :
					if(command & ~7)
						return &h->base_pointer[section][base_pos];
					break;
					case MARSHAL_PFC_FREE :
						if(!h->divided && progress < h->size[1])
							h->size[1] -= add;
						if(base_pos + add == h->base_size[section] && next_insert == ~0)
						{
							h->base_size[section] -= add;
							if(command & ~7)
								return NULL;
						}else
						{
							insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new));
							insert_new->size = insert_new->allocated = 0;
							insert_new->next = insert;
							insert_new->start = base_pos;
							insert_new->end = base_pos + add;
							*p = insert_new;
							if(command & ~7)
								return &insert_new[1];
						}
					break;
					case MARSHAL_PFC_INSERT_BEFORE :
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) * new_size);
						insert_new->allocated = new_size;
						insert_new->size = params->write_func(&insert_new[1], NULL, user);
						h->size[section] += insert_new->size;
						if(!h->divided && progress < h->size[1])
							h->size[1] += insert_new->size;
						insert_new->next = insert;
						insert_new->start = base_pos;
						insert_new->end = base_pos;
						*p = insert_new;
						if(command & ~7)
							return &insert_new[1];
					break;
					case MARSHAL_PFC_INSERT_AFTER :
						insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) * new_size);
						insert_new->allocated = new_size;
						insert_new->size = params->write_func(&insert_new[1], NULL, user);
						h->size[section] += insert_new->size;
						if(!h->divided && progress + add < h->size[1])
							h->size[1] -= insert_new->size;
						insert_new->next = insert;
						insert_new->start = base_pos + add;
						insert_new->end = base_pos + add;
						*p = insert_new;
						if(command & ~7)
							return &insert_new[1];
					break;
					case MARSHAL_PFC_EXTEND :
						if(progress + add == h->size[section] && base_pos + new_size <= h->base_allocated[section])
						{
							h->size[section] -= add;
							h->base_size[section] -= add;	
							new_size = params->write_func(&h->base_pointer[section][base_pos], &h->base_pointer[section][base_pos], user);
							if(!h->divided && progress < h->size[1])
								h->size[1] += new_size - add;
							h->size[section] += new_size;
							h->base_size[section] += new_size;	
							if(command & ~7)
								return &h->base_pointer[section][base_pos];
						}else
						{
							h->size[section] -= add;
							insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
							insert_new->allocated = new_size;
							new_size = params->write_func(&insert_new[1], &h->base_pointer[section][base_pos], user);	
							if(!h->divided && progress < h->size[1])
								h->size[1] += new_size - add;
							h->size[section] += new_size;
							insert_new->start = base_pos;
							insert_new->end = base_pos + add;
							insert_new->size = new_size;
							*p = insert_new;	
							if(command & ~7)
								return &insert_new[1];
						}
						add = new_size;
					break;
					case MARSHAL_PFC_SHRINK :
						if(progress + add == h->size[section])
						{
							h->size[section] -= add - new_size;
							h->base_size[section] -= add - new_size;
							if(!h->divided && progress < h->size[1])
								h->size[1] -= add - new_size;
						}else
						{
							h->size[section] -= add - new_size;
							if(!h->divided && progress < h->size[1])
								h->size[1] -= add - new_size;
							insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new));
							insert_new->allocated = 0;
							insert_new->start = base_pos + new_size;
							insert_new->end = base_pos + add;
							insert_new->size = 0;
							*p = insert_new;
						}	
						if(command & ~7)
							return &h->base_pointer[section][base_pos];
						add = new_size;
					break;
				}
			}
			progress += add;
			base_pos += add;
		}
	}
	if(params->test_func[MARSHAL_BT_END_OF_RECORD] != NULL)
	{

		command = params->test_func[MARSHAL_BT_END_OF_RECORD](NULL, params, 0, &new_size, user);
		if(command == MARSHAL_PFC_INSERT_AFTER || command == MARSHAL_PFC_INSERT_BEFORE)
		{
			if(base_pos + new_size <= h->base_allocated[section])
			{
				new_size = params->write_func(&h->base_pointer[section][base_pos], NULL, user);
				if(!h->divided && progress < h->size[1])
					h->size[1] += new_size;
				h->size[section] += new_size;				
				h->base_size[section] += new_size;		
				if(command & ~7)
					return &h->base_pointer[section][base_pos];
			}else
			{
				insert_new = marshal_handle_memory_allocate(h, (sizeof *insert_new) + new_size);
				add = params->write_func(&insert_new[1], NULL, user);
				if(!h->divided && progress < h->size[1])
					h->size[1] += new_size;
				insert_new->start = base_pos;
				insert_new->end = base_pos;
				insert_new->next = NULL;
				insert_new->size = add;
				h->size[section] += add;
				insert_new->allocated = new_size;
				*p = insert_new;	
				if(command & ~7)
					return &insert_new[1];
			}
		}
	}
	return NULL;
}




uint8 *marshal_find_count(MarshalHandleHeader *h, uint parse_start, uint section, uint type, uint count, size_t *offset)
{
	MarshalMemoryInsertHead *insert, *insert_new, **p;
	size_t base_pos, progress, add, new_size, next_insert;
	MarshalParseFuncCommand command;
	progress = 0;
	base_pos = 0;
	if(section && !h->divided)
	{
		parse_start += h->size[1];
		section = 0; // optimize
	}
	if(h->base_pointer[section] == NULL)
		return NULL;
	p = &h->sections[section];
	insert = h->sections[section];
	if(parse_start)
	{
		while(TRUE)
		{
			if(insert == NULL)
			{
				base_pos += parse_start - progress;
				break;
			}
			add = insert->start - base_pos; // gap
			if(progress + add > parse_start)
			{
				base_pos += parse_start - progress;
				break;
			}
			base_pos += add;
			progress += add;
			add = insert->size; // gap
			if(progress + add > parse_start)
				break;
			base_pos = insert->end;
			progress += add;
			insert = insert->next;
		}
		progress = parse_start;
	}

	next_insert = ~0;
	if(insert != NULL)
		next_insert = insert->start;

	while(progress < h->size[section])
	{
		if(next_insert == base_pos)
		{
			if(insert->size != 0)
			{		
				if(type == marshal_control_type(&insert[1]))
				{
					*offset = progress;
					return &insert[1];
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
			if(type == marshal_control_type(&h->base_pointer[section][base_pos]))
			{
				if(count-- == 0)
				{
					*offset = progress;
					return &h->base_pointer[section][base_pos];
				}
			}
			add = marshal_block_size(&h->base_pointer[section][base_pos]);
			progress += add;
			base_pos += add;
		}
	}
	return NULL;
}



/*
Insert rules:
Can only insert in front or behind, never over.

Array: Extend / shorten.

*/
/*
Struct Header
-Member
-Member
-------------
-Data
-Data

*/


void marshal_handle_insert(MarshalHandleHeader *h, uint section, size_t pos, size_t allocation, size_t (*write_func)(uint8 *buffer, void *user), void *user)
{
	MarshalMemoryInsertHead **p, *base, *insert;
	size_t t, travel = 0, base_travel = 0, last_end = 0;
	if(h->sections[section] == NULL)
	{
		insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) + allocation);
		h->sections[section] = insert;
		insert->next = NULL;
		insert->start = 0;
		insert->end = 0;
		insert->size = h->size[section] = write_func(&insert[1], user);
		insert->allocated = allocation;
		return &insert[1];
	}
	base = h->sections[section];
//	h->size[section] += size;
	if(h->size[section] == pos) // add to end
	{
		if(base->size + allocation <= base->allocated)
		{
			t = write_func(&((uint8 *)(&base[1]))[base->size], user);
			base->size += t;
			h->size[section] += t;
			return;
		}
	}

	p = &base->next;
	for(insert = base->next; insert != NULL; insert = insert->next)
	{
		if(pos <= travel + insert->start - last_end)
		{
			insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) + allocation);
			insert->next = *p;
			*p = insert;
			insert->end = insert->start = pos - travel + last_end;
			t = write_func((uint8 *)&insert[1], user);
			insert->size = t;
			h->size[section] += t;			
			insert->allocated = allocation;
			return &insert[1];
		}
		travel += insert->start - last_end;

		if(pos < travel + insert->size)
		{
			printf("Marshal Errror: trying to insert new allocation in the middle of existing block\n");
			return NULL;
		}
/*
		if(extend && pos == travel + insert->size && insert->allocated - insert->size >= size)
		{
			t = insert->size;
			insert->size += size;
			return &((uint8 *)&insert[1])[t];
		}*/
		travel += insert->size;
		last_end = insert->end;
		p = &insert->next;
	}
	insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) + allocation);
	*p = insert;
	insert->next = NULL;
	insert->end = insert->start = pos - travel + last_end;
	t = write_func((uint8 *)&insert[1], user);
	insert->size = t;
	h->size[section] += t;	
	insert->allocated = allocation;
}

uint8 *marshal_handle_insert_old(MarshalHandleHeader *h, uint section, size_t pos, size_t size, size_t allocation)
{
	MarshalMemoryInsertHead **p, *base;
	MarshalMemoryInsertHead *insert;
	size_t t, travel = 0, base_travel = 0, last_end = 0;
	if(h->sections[section] == NULL)
	{
		insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) + allocation);
		h->sections[section] = insert;
		insert->next = NULL;
		insert->start = 0;
		insert->end = 0;
		insert->size = h->size[section] = size;
		insert->allocated = allocation;
		return &insert[1];
	}
	base = h->sections[section];
	h->size[section] += size;
	if(h->size[section] == pos + size) // add to end
	{
		if(base->size + size <= base->allocated)
		{
			t = base->size;
			base->size += size;
			return &((uint8 *)(&base[1]))[t];
		}
	}


	p = &base->next;
	for(insert = base->next; insert != NULL; insert = insert->next)
	{
		if(pos <= travel + insert->start - last_end)
		{
			insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) + allocation);
			insert->next = *p;
			*p = insert;
			insert->end = insert->start = pos - travel + last_end;
			insert->size = size;
			insert->allocated = allocation;
			return &insert[1];
		}
		travel += insert->start - last_end;

		if(pos < travel + insert->size)
		{
			printf("Marshal Errror: trying to insert new allocation in the middle of existing block\n");
			return NULL;
		}
/*
		if(extend && pos == travel + insert->size && insert->allocated - insert->size >= size)
		{
			t = insert->size;
			insert->size += size;
			return &((uint8 *)&insert[1])[t];
		}*/
		travel += insert->size;
		last_end = insert->end;
		p = &insert->next;
	}
	insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) + allocation);
	*p = insert;
	insert->next = NULL;
	insert->end = insert->start = pos - travel + last_end;
	insert->size = size;
	insert->allocated = allocation;
	return &insert[1];
}

void marshal_handle_remove(MarshalHandleHeader *h, uint section, size_t pos, size_t size)
{
	MarshalMemoryInsertHead **p, *base;
	MarshalMemoryInsertHead *insert;
	size_t t, travel = 0, base_travel = 0, last_end = 0, subtraction;
	base = h->sections[section];
	p = &base->next;
	h->size[section] -= size;
	for(insert = base->next; insert != NULL; insert = insert->next)
	{
		if(pos < travel + insert->start - last_end)
		{
			insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead));
			insert->next = *p;
			*p = insert;
			insert->start = pos - (base_travel - travel);
			insert->end = insert->start + size;
			insert->size = 0;
			insert->allocated = 0;
			return;
		}
		if(pos == travel + insert->start - last_end)
		{
			while(size != 0)
			{
				if(insert == NULL)
				{
					printf("Marshal Errror: deleting.\n");
				}
				if(size < insert->size)
				{
					printf("Marshal Errror: deleting.\n");
				}
				size -= insert->size;
				insert = insert->next;
				*p = insert;
			}
			return;
		}

		travel += insert->start - last_end;
		
		p = &insert->next;
		if(pos < travel + insert->size)
		{
			subtraction = travel + insert->size - pos;
			size -= subtraction;
			insert->size -= subtraction;
			
			for(insert = insert->next; size != 0; insert = insert->next)
			{
				if(insert == NULL)
				{
					printf("Marshal Errror: deleting.\n");
				}
				if(size < insert->size)
				{
					printf("Marshal Errror: deleting.\n");
				}
				size -= insert->size;				
				*p = insert;
			}
			return;
		}
		travel += insert->size;
		last_end = insert->end;
	}
	if(h->size[section] == pos)
	{
		base->size -= size;
		return;
	}

	insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead));
	*p = insert;
	insert->next = NULL;
	insert->start = pos - travel + last_end;
	insert->end = insert->start + size;
	insert->size = 0;
	insert->allocated = 0;
}



void marshal_handle_shrink(MarshalHandleHeader *h, uint section, size_t pos, size_t old_size, size_t new_size, size_t allocation_size/*, void (*compact_func)(uint8 *old_mem, uint8 *new_mem, void *user), void *user*/)
{
	MarshalMemoryInsertHead **p, *base;
	MarshalMemoryInsertHead *insert;
	size_t t, travel = 0, base_travel = 0, last_end = 0, subtraction;
	base = h->sections[section];
	p = &base->next;
	h->size[section] -= old_size - new_size;
	for(insert = base->next; insert != NULL; insert = insert->next)
	{
		if(pos + old_size == travel + insert->start - last_end)	
		{
			insert->start -= old_size - new_size;
			return;
		}
		if(pos < travel + insert->start - last_end)
		{
			insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) * allocation_size);
			insert->next = *p;
			*p = insert;
			insert->start = pos - (base_travel - travel);
			insert->end = insert->start + old_size;
			insert->size = new_size;
			insert->allocated = allocation_size;
			memcpy(&insert[1], &((uint8 *)&base[1])[base_travel], new_size);
			return;
		}
		if(pos == travel + insert->start - last_end)
		{
			if(old_size != insert->size)
				printf("Marshal Error: rezizing memory of the wrong size\n");
			insert->size = new_size;
			return;
		}

		travel += insert->start - last_end;		
		p = &insert->next;
		travel += insert->size;
		last_end = insert->end;
	}
	if(pos + new_size == h->size[section])
	{
		base->size -= old_size - new_size;
		return;
	}
	insert = marshal_handle_memory_allocate(h, sizeof(MarshalMemoryInsertHead) * allocation_size);
	insert->next = *p;
	*p = insert;
	insert->start = pos - (base_travel - travel);
	insert->end = insert->start + old_size;
	insert->size = new_size;
	insert->allocated = allocation_size;
	memcpy(&insert[1], &((uint8 *)&base[1])[base_travel], new_size);
	return;
}


/*
  123
  \ /
ABCDEFG

ABC123EFG
*/



void marshal_buffer_print(MarshalHandleHeader *h)
{
	uint8 *buffer;
	size_t pos, size, full_size;
	MarshalMemoryInsertHead *insert;
	uint i;
	printf("Struct size %u (%u + %u)\n", (uint)h->size[0] + (uint)h->size[1], (uint)h->size[0], (uint)h->size[1]);

	for(i = 0; i < 2; i++)
	{
		if(h->base_pointer[i] != NULL)
		{
			printf("Base Size: %u\n", (uint)h->base_size[i]);
			f_print_raw(h->base_pointer[i], h->base_size[i]);
		}else
			printf("No Base pointer\n");

		for(insert = h->sections[i]; insert != NULL; insert = insert->next)
		{
			printf("\nStart: %u\n", (uint)insert->start);
			printf("End: %u\n", (uint)insert->end);
			printf("Size: %u\n", (uint)insert->size);
			f_print_raw((uint8 *)&insert[1], insert->size);
		}
		if(i < 1)
			printf("Next section\n");
	}
	printf("Composite : ----------------------------\n");
	full_size = h->size[0] + h->size[1];
	for(pos = 0; pos < full_size; pos += size)
	{
		buffer = marshal_handle_find(h, pos, &size);
		f_print_raw(buffer, size);
	}
	printf("End ----------------------------\n");
}

size_t marshal_write_string(uint8 *data, void *user)
{
	uint8 *string;
	size_t i;
	string = user;
	for(i = 0; string[i] != 0; i++)
		data[i] = (uint8)string[i];
	return i;
}

/*
Operation list:
	Add/remove struct members:
	Add/remove allocations.

	Lets consider this sections!
	Add, // all
	Remove, // all
	grow, // One or two 
	shrink. //



*/



/*
{
	int *i;
	float *f;
	i = malloc(sizeof *i);
	f = malloc(sizeof *f);



	free(i);
	free(f);
}

{
	int *i;
	float *f;
	MyStruct *s;
	i = malloc((sizeof *i) * 200 + (sizeof *f) * 50 + sizeof(MyStruct));
	f = (float *)&i[200];
	s = (MyStruct *)&f[50];




	free(i);
}



{
	MyStruct *s;
	int *i;
	float *f;
	s = malloc((sizeof *i) * 200 + (sizeof *f) * 50 + sizeof(MyStruct));
	s->array_of_floats = (float *)&s[1];
	s->array_of_ints = (MyStruct *)&s->array_of_floats[50];




	free(s);
}*/

#endif