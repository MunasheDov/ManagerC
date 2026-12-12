#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"
//MarshalTypeID marshal_enum_allocate(MarshalHandleHeader *h, char *name, uint count, char **enum_names, int64 *values)

MarshalTypeID marshal_enum_allocate(MarshalHandleHeader *h, char *name, uint count, char **enum_names, void *values, MarshalTypeID value_type)
{
	MarshalTypeID id;
	size_t size;
	uint orderd = MARSHAL_BT_ENUM_UNORDERD;
	uint8 *buffer;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_enum_allocate called on a write protected header");
#endif
		return 0;
	}
	if(values == NULL)
	{
		value_type = ~0;
		orderd = MARSHAL_BT_ENUM_ORDERD;
	}
	size = marshal_pack_enum_pack_sizeof(name, count, value_type, enum_names, TRUE);
	h->type_next[orderd] += MARSHAL_TYPE_CUSTOM_ID_GAP;
	id = h->type_next[orderd];
	buffer = marshal_handle_add_to_end(h, orderd, size, size);
	if(buffer == NULL)
		return 0;
	marshal_pack_enum_pack(buffer, id, name, count, value_type, values, enum_names, TRUE);
	h->flags |= MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	return id;
}



uint marshal_enum_get(MarshalHandleHeader *h, MarshalTypeID id, char **name, char *enum_names[256], MarshalTypeID *value_type, MarshalEnumValueBuffer *values)
{
	MarshalTypeID order_type;
	uint member_count;
	int64 i;
	size_t size;
	uint8 *buffer;
	if((buffer = marshal_handle_parse_enum_find(h, id)) == NULL)
		return 0;
	
	if(value_type == NULL)
		value_type = &order_type;
	marshal_pack_enum_unpack(buffer, name, &member_count, value_type, values, enum_names);
	return member_count;
}

uint marshal_enum_typed_get(MarshalHandleHeader *h, MarshalTypeID id, char **name, char *enum_names[256], MarshalTypeID value_type_requested, void *output_values)
{
	MarshalEnumValueBuffer value_buffer;
	MarshalConvertParam param;
	MarshalTypeID value_type;
	uint member_count;
	int64 i;
	size_t size;
	uint8 *buffer;
	if((buffer = marshal_handle_parse_enum_find(h, id)) == NULL)
		return 0;
	marshal_pack_enum_unpack(buffer, name, &member_count, &value_type, &value_buffer, enum_names);
	marshal_generated_conversion_read((uint8 *)&value_buffer, output_values, (uint8)(value_type_requested << 4 | value_type), member_count << marshal_type_shift[value_type_requested]);
	return member_count;
}



MarshalTypeID marshal_enum_iterator(MarshalHandleHeader *h, size_t *offset, char **name, uint *member_count, char *enum_names[256], MarshalTypeID *value_type)
{
	uint mc;
	size_t size;
	uint8 *data;
	MarshalTypeID type_buffer;
	if(*offset == ~0)
		return 0;
	if(value_type == NULL)
		value_type = &type_buffer;
	if(*offset < h->sections[MARSHAL_BT_ENUM_ORDERD].size)
	{
		data = marshal_handle_memory_find(h, MARSHAL_BT_ENUM_ORDERD, *offset, &size);
		if(data == 0)
			return 0;
		if(member_count == NULL)
			member_count = &mc;
		*offset += marshal_pack_enum_unpack(data, name, member_count, value_type, NULL, enum_names);
		return MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
	}
	data = marshal_handle_memory_find(h, MARSHAL_BT_ENUM_UNORDERD, *offset - h->sections[MARSHAL_BT_ENUM_ORDERD].size, &size);
	if(data == 0)
		return 0;
	if(member_count == NULL)
		member_count = &mc;
	*offset += marshal_pack_enum_unpack(data, name, member_count, value_type, NULL, enum_names);
	return MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
}


MarshalParseFuncOutput marshal_enum_destroy_test(uint8 *data, size_t *add, void *user)
{
	*add = MARSHAL_PACK_ENUM_SIZE_GET(data);
	if((*(MarshalTypeID *)user) == MARSHAL_PACK_ENUM_TYPE_ID_GET(data))
		return MARSHAL_P_FOUND_AND_STOP;
	return MARSHAL_P_NONE;

}

void marshal_enum_destroy(MarshalHandleHeader *h, MarshalTypeID id)
{
	uint32 type, compressed;
	type = id & 3;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_enum_destroy called on a write protected header");
#endif
		return;
	}
	compressed = (id - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
	if(type == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
		marshal_handle_parse_erase_all(h, MARSHAL_BT_ENUM_ORDERD, marshal_enum_destroy_test, &compressed);
	else if(type == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
		marshal_handle_parse_erase_all(h, MARSHAL_BT_ENUM_ORDERD, marshal_enum_destroy_test, &compressed);
	marshal_struct_replace_reference_to_type(h, id, MARSHAL_TYPE_UINT8);
	marshal_union_delete_reference_to_type(h, id);
	h->flags = MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
}



typedef struct{
	char *name; 
	uint count;
	char **enum_names;
	void *values;
	MarshalTypeID value_type;
	size_t new_size;
	MarshalTypeID id;
}MarshalEnumRedefineParams;


MarshalParseFuncOutput marshal_enum_redefine_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalEnumRedefineParams *p;
	p = (MarshalEnumRedefineParams *)user;
	*add = MARSHAL_PACK_ENUM_SIZE_GET(data);
	if(p->id != MARSHAL_PACK_ENUM_TYPE_ID_GET(data))
		return MARSHAL_P_NONE;
	if(*add == p->new_size)
	{
		if(p->new_size <= 4096)
		{
			uint8 stack_buffer[4096];
			marshal_pack_enum_pack(stack_buffer, ((MarshalEnumRedefineParams *)user)->id, ((MarshalEnumRedefineParams *)user)->name, ((MarshalEnumRedefineParams *)user)->count, ((MarshalEnumRedefineParams *)user)->value_type, ((MarshalEnumRedefineParams *)user)->values, ((MarshalEnumRedefineParams *)user)->enum_names, TRUE);
			memcpy(data, stack_buffer, p->new_size);
		}else
		{
			uint8 *heap_buffer;
			heap_buffer = malloc(p->new_size);
			if(heap_buffer != NULL)
			{
				marshal_pack_enum_pack(heap_buffer, ((MarshalEnumRedefineParams *)user)->id, ((MarshalEnumRedefineParams *)user)->name, ((MarshalEnumRedefineParams *)user)->count, ((MarshalEnumRedefineParams *)user)->value_type, ((MarshalEnumRedefineParams *)user)->values, ((MarshalEnumRedefineParams *)user)->enum_names, TRUE);
				memcpy(data, heap_buffer, p->new_size);
				free(heap_buffer);
			}
		}
		return MARSHAL_P_NONE_AND_STOP;
	}
	*new_size = p->new_size;
	return MARSHAL_P_FOUND_AND_STOP;
}


void marshal_enum_redefine_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	if(old_data != new_data)
		marshal_pack_enum_pack(new_data, ((MarshalEnumRedefineParams *)user)->id, ((MarshalEnumRedefineParams *)user)->name, ((MarshalEnumRedefineParams *)user)->count, ((MarshalEnumRedefineParams *)user)->value_type, ((MarshalEnumRedefineParams *)user)->values, ((MarshalEnumRedefineParams *)user)->enum_names, TRUE);
	else if(((MarshalEnumRedefineParams *)user)->new_size <= 4096)
	{
		uint8 stack_buffer[4096];
		marshal_pack_enum_pack(stack_buffer, ((MarshalEnumRedefineParams *)user)->id, ((MarshalEnumRedefineParams *)user)->name, ((MarshalEnumRedefineParams *)user)->count, ((MarshalEnumRedefineParams *)user)->value_type, ((MarshalEnumRedefineParams *)user)->values, ((MarshalEnumRedefineParams *)user)->enum_names, TRUE);
		memcpy(new_data, stack_buffer, ((MarshalEnumRedefineParams *)user)->new_size);
	} else
	{
		uint8 *heap_buffer;
		heap_buffer = malloc(((MarshalEnumRedefineParams *)user)->new_size);
		if(heap_buffer != NULL) // FIX ME (if malloc fails then everything goes to hell! Should this be able to fail?);
		{
			marshal_pack_enum_pack(heap_buffer, ((MarshalEnumRedefineParams *)user)->id, ((MarshalEnumRedefineParams *)user)->name, ((MarshalEnumRedefineParams *)user)->count, ((MarshalEnumRedefineParams *)user)->value_type, ((MarshalEnumRedefineParams *)user)->values, ((MarshalEnumRedefineParams *)user)->enum_names, TRUE);
			memcpy(new_data, heap_buffer, ((MarshalEnumRedefineParams *)user)->new_size);
			free(heap_buffer);
		}
	}
}

MarshalTypeID marshal_enum_replace(MarshalHandleHeader *h, MarshalTypeID id, char *name, uint count, char **enum_names, void *values, MarshalTypeID value_type)
{
	MarshalEnumRedefineParams params;
	uint32 compressed;
	MarshalTypeID new_id;
	size_t size;
	uint orderd = MARSHAL_BT_ENUM_UNORDERD;
	uint8 *buffer;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_enum_replace called on a write protected header");
#endif
		return 0;
	}

	if((id & 1) != (values != NULL))
	{
		new_id = marshal_enum_allocate(h, name, count, enum_names, values, value_type);
		if((id & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
			marshal_handle_parse_erase_all(h, MARSHAL_BT_ENUM_ORDERD, marshal_enum_destroy_test, &id);
		else
			marshal_handle_parse_erase_all(h, MARSHAL_BT_ENUM_UNORDERD, marshal_enum_destroy_test, &id);
		marshal_struct_replace_reference_to_type(h, id, new_id);
		return new_id;
	}
	if(values == NULL)
		value_type = MARSHAL_TYPE_END_OF_NUMBERS;
	params.name = name; 
	params.count = count;
	params.enum_names = enum_names;
	params.values = values;
	params.value_type = value_type;
	params.id = id;
	params.new_size = marshal_pack_enum_pack_sizeof(name, count, value_type, enum_names, TRUE);
	marshal_handle_parse_grow_all(h, MARSHAL_BT_ENUM_ORDERD + (id & 1), marshal_enum_redefine_func, marshal_enum_redefine_write_func, &params);
	h->flags = MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	return id;
}
