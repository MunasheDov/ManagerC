
#include <string.h>
#include "forge.h"
#include "marshal.h"

#ifdef DEPRECATED
#define MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE 512

boolean marshal_transform_struct_free_add_to_list(void ***pointers, uint64 *pointers_found, void *pointer)
{
	void **list;
	uint64 i, count;
	list = *pointers;
	count = *pointers_found;
	for(i = 0; i < count; i++)
		if(list[i] == pointer)
			return FALSE;
	if(count >= MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE && count % MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE == 0)
	{
		if(count == MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE)
			*pointers = list = malloc(sizeof(void **) * MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE * 2);
		else
			*pointers = list = realloc(list, sizeof(void **) * (i + MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE));
	}
	list[i] = pointer;
	(*pointers_found)++;
	return TRUE;
}


void **marshal_transform_struct_free_internal(MarshalHandleHeader *h, MarshalTypeID type, uint8 *buffer, uint64 array_length, void **pointers, uint64 *pointers_found)
{
	void (*type_convert_func)(void* read, void* write, MarshalConvertParam * param);
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	uint8 *struct_end, *struct_pointer, *union_pointer, *union_end;
	MarshalTypeID counter_type, type_type;
	uint64 i, size64;
	uint32 indirection = 0, vector, unit_or_count, counter_offset, type_offset, union_id;
	size_t add, offset, member_size_of = 0, struct_size_of = 0, alignment = 1, dummy_size_of;
	MarshalMemoryLayout *layout;
	void *pointer, *null_pointer = NULL, *dummy;
	char *name;

//	if(array_length > 1)
		struct_size_of = marshal_memory_sizeof(h, type, &add);

	struct_pointer = marshal_handle_parse_struct_find(h, type);
	struct_end = struct_pointer + (MARSHAL_PACK_STRUCT_SIZE_GET(struct_pointer));

	offset = 0;
	for(struct_pointer += MARSHAL_STRUCT_HEADER_SIZE(struct_pointer); struct_pointer < struct_end; struct_pointer += MARSHAL_STRUCT_MEMBER_SIZE(struct_pointer))
	{
		marshal_member_unpack(struct_pointer, &type, &vector, &name, &unit_or_count, &dummy, &layout);
		offset = MARSHAL_ALIGN_TO_MINUS_ONE(offset, alignment);
		if(MARSHAL_TYPE_IS_UNION(type))
		{
			union_pointer = marshal_handle_parse_union_find(h, type);
			union_end = union_pointer + (MARSHAL_PACK_STRUCT_SIZE_GET(union_pointer));
			memcpy(&type_offset, &layout->type_offset, sizeof(uint32));
			if(type_offset != ~0)
			{
				type_convert_func = marshal_generated_lookup_table[MARSHAL_TYPE_UINT32 | ((uint)layout->type_type << 4)];
				memcpy(&counter_offset, &layout->counter_offset, sizeof(uint32));
				convert_func = NULL;
				if(counter_offset != ~0)
					convert_func = marshal_generated_lookup_table[MARSHAL_TYPE_UINT64 | ((uint)layout->counter_type << 4)];
				for(union_pointer += MARSHAL_STRUCT_HEADER_SIZE(union_pointer); union_pointer < union_end; union_pointer += MARSHAL_STRUCT_MEMBER_SIZE(union_pointer))
				{
					marshal_member_unpack(union_pointer, &type, &vector, &dummy, &unit_or_count, &dummy, &layout);
					if(indirection)
					{
						vector = 1;
						for(i = 0; i < array_length; i++)
						{
							memcpy(&pointer, &buffer[struct_size_of * i + offset], sizeof(void *));
							if(pointer != NULL)
							{
								type_convert_func(&buffer[struct_size_of * i + type_offset], &union_id, NULL);
								if(union_id == unit_or_count)
								{
									if(marshal_transform_struct_free_add_to_list(&pointers, pointers_found, pointer))
									{
										if(MARSHAL_TYPE_IS_STRUCT(type))
										{
											if(convert_func != NULL)
												convert_func(&buffer[struct_size_of * i + counter_offset], &vector, NULL);
											pointers = marshal_transform_struct_free_internal(h, type, pointer, vector, pointers, pointers_found);
										}
									}
									memcpy(&buffer[struct_size_of * i + offset], &null_pointer, sizeof(void *));
								}
							}		
						}
					}else if(MARSHAL_TYPE_IS_STRUCT(type))
					{
						for(i = 0; i < array_length; i++)
						{
							type_convert_func(&buffer[struct_size_of * i + type_offset], &union_id, NULL);
							if(union_id == unit_or_count)
							{
								if(marshal_transform_struct_free_add_to_list(&pointers, pointers_found, pointer))
									pointers = marshal_transform_struct_free_internal(h, type, pointer, vector, pointers, pointers_found);
							}
						}
					}
				}
			}
		}else if(indirection)
		{
			if(MARSHAL_TYPE_IS_STRUCT(type))
			{
				memcpy(&counter_offset, &layout->counter_offset, sizeof(uint32));
				if(counter_offset != ~0)
				{
					convert_func = marshal_generated_lookup_table[MARSHAL_TYPE_UINT64 | ((uint)layout->counter_type << 4)];
				
					for(i = 0; i < array_length; i++)
					{
						memcpy(&pointer, &buffer[struct_size_of * i + offset], sizeof(void *));
						if(pointer != NULL)
						{
							convert_func(&buffer[struct_size_of * i + counter_offset], &size64, NULL);
							if(marshal_transform_struct_free_add_to_list(&pointers, pointers_found, pointer))
								pointers = marshal_transform_struct_free_internal(h, type, pointer, size64, pointers, pointers_found);
							memcpy(&buffer[struct_size_of * i + offset], &null_pointer, sizeof(void *));
						}
					}
				}else
				{
					for(i = 0; i < array_length; i++)
					{
						memcpy(&pointer, &buffer[struct_size_of * i + offset], sizeof(void *));
						if(pointer != NULL)
						{
							if(marshal_transform_struct_free_add_to_list(&pointers, pointers_found, pointer))
								pointers = marshal_transform_struct_free_internal(h, type, pointer, i, pointers, pointers_found);			
							memcpy(&buffer[struct_size_of * i + offset], &null_pointer, sizeof(void *));
						}
					}
				}
			}else
			{
				for(i = 0; i < array_length; i++)
				{
					memcpy(&pointer, &buffer[struct_size_of * i + offset], sizeof(void *));
					if(pointer != NULL)				
					{
						marshal_transform_struct_free_add_to_list(&pointers, pointers_found, pointer);
						memcpy(&buffer[struct_size_of * i + offset], &null_pointer, sizeof(void *));
					}
				}
			}
		}
		offset += member_size_of;
	}
	return pointers;
}


void marshal_transform_struct_free(MarshalHandleHeader *h, MarshalTypeID type, uint8 *buffer, uint64 array_length)
{
	uint64 i, pointers_found = 0;
	void **pointers, *pointer_buffer[MARSHAL_TRANSFORM_STRUCT_FREE_POINTER_BUFFER_SIZE];
	pointers = marshal_transform_struct_free_internal(h, type, buffer, array_length, pointer_buffer, &pointers_found);
	for(i = 0; i < pointers_found; i++)
		free(pointers[i]);
	if(pointers != pointer_buffer)
		free(pointers);
	pointers_found = 0;
}

#endif