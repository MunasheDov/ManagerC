#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

MarshalTypeID marshal_union_allocate(MarshalHandleHeader *h, char *name, uint member_count, MarshalTypeID *union_members)
{
	MarshalTypeID id;
	size_t size;
	uint8 *buffer;
#ifdef MARSHAL_DEBUG
	uint i, j;
	for(i = 0; i < member_count && MARSHAL_TYPE_IS_POINTER(union_members[i]); i++);
	if(i < member_count)
	{
		printf("Marshal Error: A union can only contain members of pointer type.\n");
		return 0;
	}

	for(i = 0; i < member_count; i++)
	{
		for(j = i + 1; j < member_count; j++)
		{
			if(union_members[i] == union_members[j])
			{
				printf("Marshal Error: A union has multiple copies of the same type in it.\n");
				return 0;
			}
		}
	}
#endif
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_union_allocate called on a write protected header");
#endif
		return 0;
	}
	size = marshal_pack_union_pack_sizeof(name, member_count, union_members);
	h->type_next[MARSHAL_BT_UNION] += MARSHAL_TYPE_CUSTOM_ID_GAP;
	id = h->type_next[MARSHAL_BT_UNION];
	buffer = marshal_handle_add_to_end(h, MARSHAL_BT_UNION, size, size);
	if(buffer == NULL)
		return 0;
	marshal_pack_union_pack(buffer, id, name, member_count, union_members);
	h->flags = MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	return id;
}

uint8 *marshal_union_get(MarshalHandleHeader *h, MarshalTypeID id, char **name, uint *member_count)
{
	uint8 *buffer;
	if((buffer = marshal_handle_parse_union_find(h, id)) == NULL)
		return 0;
	marshal_pack_union_unpack(buffer, name, member_count);
	return buffer;
}



boolean marshal_union_match_test(MarshalHandleHeader *h, MarshalTypeID id, MarshalTypeID type)
{
	uint member_count;
	uint8 *buffer;
	if((buffer = marshal_handle_parse_union_find(h, id)) == NULL)
		return FALSE;
	return marshal_pack_union_member_test(buffer, type);
}


uint8 *marshal_union_iterator(MarshalHandleHeader *h, size_t *offset, char **name, MarshalTypeID *type_id, uint *member_count)
{
	size_t size;
	uint8 *data;
	if(*offset == ~0)
		return NULL;
	data = marshal_handle_memory_find(h, MARSHAL_BT_UNION, *offset, &size);
	if(data == 0)
		return NULL;
	if(type_id != NULL)
		*type_id = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
	*offset += marshal_pack_union_unpack(data, name, member_count);
	return data;
}


MarshalParseFuncOutput marshal_union_remove_member_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalTypeID union_members[256], type;
	uint i, member_count;
	char *name;
	size_t array, content_size;
	type = *(MarshalTypeID *)user;
	*add = marshal_pack_union_unpack(data, &name, &member_count);	
	for(i = 0; i < member_count && union_members[i] != type; i++);
	if(i < member_count)
	{
		union_members[i] = union_members[--member_count];
		marshal_pack_union_pack(data, MARSHAL_PACK_UNION_TYPE_ID_GET(data), name, member_count, union_members);
		return MARSHAL_P_FOUND_AND_KEEP_GOING;
	}	
	return MARSHAL_P_NONE;
}

void marshal_union_delete_reference_to_type(MarshalHandleHeader *h, MarshalTypeID id)
{
	marshal_handle_parse_shrink_all(h, MARSHAL_BT_UNION, marshal_union_remove_member_func, &id);

}

MarshalParseFuncOutput marshal_union_destroy_test(uint8 *data, size_t *add, void *user)
{
	*add = MARSHAL_PACK_UNION_SIZE_GET(data);
	if((*(MarshalTypeID *)user) == (MarshalTypeID)data[1])
	{
		((MarshalTypeID *)user)[1] = marshal_pack_union_unpack_first_member(data);
		return MARSHAL_P_FOUND_AND_STOP;
	}
	return MARSHAL_P_NONE;
}

void marshal_union_destroy(MarshalHandleHeader *h, MarshalTypeID id)
{
	uint32 type, compressed[2];
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_union_destroy called on a write protected header");
#endif
		return;
	}
	type = id & 3;
	compressed[0] =	(id - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
	compressed[1] = ~0; 
	marshal_handle_parse_erase_all(h, MARSHAL_BT_UNION, marshal_union_destroy_test, compressed);
	marshal_struct_replace_reference_to_type(h, id, compressed[1]);
	h->flags = MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
}

typedef struct{
	char *name; 
	uint member_count;
	MarshalTypeID *union_members;
	size_t new_size;
	MarshalTypeID id;
}MarshalUnionRedefineParams;


MarshalParseFuncOutput marshal_union_redefine_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalUnionRedefineParams *p;
	p = (MarshalUnionRedefineParams *)user;
	*add = MARSHAL_PACK_UNION_SIZE_GET(data);
	if(p->id != MARSHAL_PACK_UNION_TYPE_ID_GET(data))
		return MARSHAL_P_NONE;
	*new_size = p->new_size;
	return MARSHAL_P_FOUND_AND_STOP;
}


void marshal_union_redefine_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	if(old_data == new_data)
	{
		char *name, name_buffer[MARSHAL_LIMIT_NAME_SIZE_MAX];
		uint i;
		name = ((MarshalUnionRedefineParams *)user)->name;
		for(i = 0; i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1; i++)
			name_buffer[i] = name[i];
		name_buffer[i] = '\0';
		marshal_pack_union_pack(new_data, ((MarshalUnionRedefineParams *)user)->id, name_buffer, ((MarshalUnionRedefineParams *)user)->member_count, ((MarshalUnionRedefineParams *)user)->union_members);
	}else
		marshal_pack_union_pack(new_data, ((MarshalUnionRedefineParams *)user)->id, ((MarshalUnionRedefineParams *)user)->name, ((MarshalUnionRedefineParams *)user)->member_count, ((MarshalUnionRedefineParams *)user)->union_members);
}

void marshal_union_redefine(MarshalHandleHeader *h, MarshalTypeID id, char *name, uint member_count, MarshalTypeID union_members[MARSHAL_LIMIT_MEMBERS_OF_A_UNION])
{
	MarshalUnionRedefineParams params;
	uint8 *buffer;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_union_redefine called on a write protected header");
#endif
		return;
	}
	params.name = name;
	params.member_count = member_count;
	params.union_members = union_members;
	params.id = id;
	params.new_size = marshal_pack_union_pack_sizeof(name, member_count, union_members);
	marshal_handle_parse_grow_all(h, MARSHAL_BT_UNION, marshal_union_redefine_func, marshal_union_redefine_write_func, &params);
	h->flags = MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
}
