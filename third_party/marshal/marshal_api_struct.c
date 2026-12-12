#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"


boolean marshal_struct_member_debug_validate(MarshalStructMember *members)
{
	uint i;
	if(MARSHAL_TYPE_IS_ENUM(members->type))
	{
		if(members->vector != 1)
		{
			printf("Marshal Error: Struct member of type enum can not be a vector.\n");
			return FALSE;
		}
	}
	if(MARSHAL_TYPE_IS_POINTER(members->type))
	{
		if(members->vector != 1)
		{
			printf("Marshal Error: Struct member of a pointer type can not be a vector.\n");
			return FALSE;
		}
	}
	if(members->name == NULL)
	{
		printf("Marshal Error: Struct members needs a name.\n");
		return FALSE;
	}
	if(members->name[0] == '\0' || members->name[1] == '\0' || members->name[2] == '\0')
	{
		printf("Marshal Error: Struct member needs a name at least 3 characters long excluding null character termination.\n");
		return FALSE;
	}
	for(i = 0; i < MARSHAL_LIMIT_NAME_SIZE_MAX && members->name[i] != '\0'; i++);
	if(members->name[i] != '\0')
	{
		printf("Marshal Error: Struct member needs can at most be MARSHAL_LIMIT_NAME_SIZE_MAX (%u) bytes long inluding null character termination.\n", (uint)MARSHAL_LIMIT_NAME_SIZE_MAX);
		return FALSE;
	}
	return TRUE;
}


MarshalTypeID marshal_struct_allocate(MarshalHandleHeader *h, char *struct_name, char *struct_comment, uint8 unit, uint member_count, MarshalStructMember *members)
{
	MarshalTypeID type_id;
	uint8 *data;
	size_t size;
	uint i;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
		return 0;
#ifdef MARSHAL_DEBUG
	for(i = 0; i < member_count; i++)
		if(!marshal_struct_member_debug_validate(&members[i]))
			return 0;
#endif
	size = marshal_struct_pack_sizeof(struct_name, struct_comment);
	for(i = 0; i < member_count; i++)
		size += marshal_member_pack_sizeof_new(&members[i]);
	data = marshal_handle_add_to_end(h, MARSHAL_BT_STRUCT, size, size * 2);
	if(data == NULL)
		return 0;
	h->type_next[MARSHAL_BT_STRUCT] += MARSHAL_TYPE_CUSTOM_ID_GAP;
	type_id = h->type_next[MARSHAL_BT_STRUCT];
	size = marshal_struct_pack(data, type_id, struct_name, struct_comment, unit);
	for(i = 0; i < member_count; i++)
		size += marshal_member_pack_new(&data[size], &members[i]);
	marshal_struct_pack_size(data, size);
	h->flags |= MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	return type_id;
}



boolean	marshal_struct_member_lookup_by_name(MarshalHandleHeader *h, MarshalTypeID struct_id, char *name,
																								MarshalTypeID *type,
																								uint32 *unit,
																								uint32 *vector,
																								char **comment,
																								MarshalStructMemberRange *range,
																								MarshalStructMemberDefaults *default_value,
																								size_t *offset,
																								size_t *struct_size)
{
	
	size_t size_of;
	char *n, *c;
	uint8 *data, *end;
	uint i;
	uint32 u32;
	void *pointer;
	
#ifdef MARSHAL_DEBUG
	if(struct_id < MARSHAL_TYPE_CUSTOM_ID_START && (struct_id & 2) != 0)
	{
		printf("Marshal Error: Calling marshal_struct_member_lookup_by_name with a type that isnt a struct\n");
		return FALSE;
	}
#endif
	if((data = marshal_handle_parse_struct_find(h, struct_id)) == NULL)
		return FALSE;
	end = data + MARSHAL_PACK_STRUCT_SIZE_GET(data);
	size_of = 0;
	for(data += MARSHAL_STRUCT_HEADER_SIZE(data); data < end;)
	{
		n = MARSHAL_STRUCT_MEMBER_NAME(data);
		for(i = 0; name[i] != '\0' && name[i] == n[i]; i++);
		if(name[i] == n[i])
		{
			if(type == NULL)
				type = &u32;
			if(unit == NULL)
				unit = &u32;
			if(vector == NULL)
				vector = &u32;
			if(comment == NULL)
				comment = &c;
			data += marshal_member_unpack(data, type, vector, &n, unit, range, default_value, comment);
			if(offset != NULL)
				*offset = size_of;			
			if(struct_size != NULL)
				*struct_size = size_of + marshal_member_skip_to_end(data, end - data);
			return TRUE;

		}
		size_of += MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
		data += MARSHAL_STRUCT_MEMBER_SIZE(data);
	}
	return FALSE;
}

boolean	marshal_struct_member_lookup_by_names(MarshalHandleHeader *h, MarshalTypeID struct_id, char *name, MarshalStructMember *member, size_t *offset, size_t *struct_size)
{

	size_t size_of;
	char *n;
	uint8 *data, *end;
	uint i;
	void *pointer;

#ifdef MARSHAL_DEBUG
	if(struct_id < MARSHAL_TYPE_CUSTOM_ID_START && (struct_id & 2) != 0)
	{
		printf("Marshal Error: Calling marshal_struct_member_lookup_by_names with a type that isnt a struct\n");
		return FALSE;
	}
#endif
	if((data = marshal_handle_parse_struct_find(h, struct_id)) == NULL)
		return FALSE;
	end = data + MARSHAL_PACK_STRUCT_SIZE_GET(data);
	size_of = 0;
	for(data += MARSHAL_STRUCT_HEADER_SIZE(data); data < end;)
	{
		n = MARSHAL_STRUCT_MEMBER_NAME(data);
		for(i = 0; name[i] != '\0' && name[i] == n[i]; i++);
		if(name[i] == n[i])
		{
			data += marshal_member_unpack_new(data, member);
			if(offset != NULL)
				*offset = size_of;
			if(struct_size != NULL)
				*struct_size = size_of + marshal_member_skip_to_end(data, end - data);
			return TRUE;

		}
		size_of += MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
		data += MARSHAL_STRUCT_MEMBER_SIZE(data);
	}
	return FALSE;
}



boolean marshal_struct_member_lookup_by_name_internal(MarshalHandleHeader *h, MarshalTypeID struct_id, 
																					char *name,
																					MarshalTypeID *type,
																					size_t *size_of_member,
																					size_t *offset,
																					size_t *struct_size)
{
	
	size_t add, size_of, add_size_of;
	char *n;
	uint32 compare;
	uint8 *data, *end;
	uint i, j;
	union{
		uint32 integer;
		char bytes[4];
	}merge;
#ifdef MARSHAL_DEBUG
	if(struct_id < MARSHAL_TYPE_CUSTOM_ID_START && (struct_id & 2) != 0)
	{
		printf("Marshal Error: Calling marshal_struct_member_lookup_by_name_internal with a type that isnt a struct\n");
		return FALSE;
	}
#endif
	if((data = marshal_handle_parse_struct_find(h, struct_id)) == NULL)
		return FALSE;
	size_of = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	end = data + size_of;
	size_of = 0;
//	for(i = 0; name[i] != '\0' && name[i] != '.'; i++);

	merge.integer = 0;
	for(i = 0; i < sizeof(uint32); i++)
	{
		if(name[i] == '\0')
			break;
		merge.bytes[i] = name[i];
	}
	for(data += MARSHAL_STRUCT_HEADER_SIZE(data); data < end; data += MARSHAL_STRUCT_MEMBER_SIZE(data))
	{
		n = MARSHAL_STRUCT_MEMBER_NAME(data);
		memcpy(&compare, n, sizeof(uint32));
		if(compare == merge.integer)
		{
			if(n[3] == '\0')
				goto skip_long_test;
			for(j = sizeof(uint32); n[j] != '\0' && name[j] == n[j]; j++);
			if(name[j] == n[j])
			{
				skip_long_test :
				add = marshal_member_unpack_limited(data, type, size_of_member);	
				*offset = size_of;
				if(struct_size == NULL)
					return TRUE;
				size_of += *size_of_member;
				data += add;
				*struct_size = size_of + marshal_member_skip_to_end(data, end - data);
				return TRUE;
			}
		}
		size_of += MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
	}
	if(struct_size == NULL)
		return FALSE;
	*struct_size = size_of;
	return FALSE;
}

typedef struct{
	MarshalStructMember members;
	uint32 struct_id;
	size_t packled_size;
	size_t old_size_of;
	size_t new_size_of;
}MarshalAPIStructMemberAddParam;

MarshalParseFuncOutput marshal_struct_member_add_struct_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalAPIStructMemberAddParam *p;
	size_t size_of;
	char *name, *n;
	uint8 *end;
	uint i;
	*add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	p = (MarshalAPIStructMemberAddParam *)user;
	i = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
	if(p->struct_id != i)
		return MARSHAL_P_NONE;
	end = data + *add;
	p->old_size_of = 0;
	for(data += MARSHAL_STRUCT_HEADER_SIZE(data); data < end; data += MARSHAL_STRUCT_MEMBER_SIZE(data))
	{
		name = MARSHAL_STRUCT_MEMBER_NAME(data);
		n = p->members.name;
		for(i = 0; name[i] != '\0' && name[i] == n[i]; i++);
		if(name[i] == n[i])
		{
			p->new_size_of = 0;
			return MARSHAL_P_NONE_AND_STOP;
		}
		p->old_size_of += MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
	}
	*new_size = *add + marshal_member_pack_sizeof_new(&p->members);
	return MARSHAL_P_FOUND_AND_STOP;
}

void marshal_struct_member_add_struct_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	MarshalAPIStructMemberAddParam *p;
	size_t size, size_of = 0, pos, add, packed_size;
	uint32 size_of32;
	p = (MarshalAPIStructMemberAddParam *)user;
	packed_size = MARSHAL_PACK_STRUCT_SIZE_GET(old_data);
	if(old_data != new_data)
		memcpy(new_data, old_data, packed_size);
	add = marshal_member_pack_new(&new_data[packed_size], &p->members);
	p->new_size_of = p->old_size_of;
	size_of32 = p->members.vector;
	if(p->members.type < MARSHAL_TYPE_CUSTOM_ID_START)
		size_of32 <<= marshal_type_shift[p->members.type];
	else if(MARSHAL_TYPE_IS_POINTER(p->members.type))
		size_of32 *= sizeof(uint32);
	p->new_size_of += size_of32;
	marshal_struct_pack_size(new_data, packed_size + add);
}


MarshalParseFuncOutput marshal_struct_member_add_allocation_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalAPIStructMemberAddParam *p;
	size_t array, content_size, folds;
	p = (MarshalAPIStructMemberAddParam *)user;
	*add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
	if(p->struct_id != MARSHAL_PACK_ALLOCATION_TYPE_GET(data))
		return MARSHAL_P_NONE;
	content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(data);
	if(p->old_size_of == 0 || content_size == 0)
		array = 1;
	else
		array = content_size / p->old_size_of; 
	array *= p->new_size_of;
	if(array == 0 || p->new_size_of == 0)
		array += 0;
	folds = MARSHAL_PACK_ALLOCATION_FOLDS_GET(data);
	*new_size = MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(array, folds);
	if(*new_size > 100)
		p += 0;
	return MARSHAL_P_FOUND_AND_KEEP_GOING;
}

void marshal_struct_member_add_allocation_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	MarshalAPIStructMemberAddParam *p;
	size_t array, content_size, old_size_of, new_size_of, add_size;
	uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], dimensions_count;
	MarshalTypeID type; 
	uint i;
	MarshalAllocationID allocation_id;
	uint8 *read, *write;
	p = (MarshalAPIStructMemberAddParam *)user;
	read = marshal_pack_allocation_unpack(old_data, &content_size, &type, &allocation_id, dimensions, &dimensions_count);
	old_size_of = p->old_size_of;
	new_size_of = p->new_size_of;
	if(old_size_of == 0 || content_size == 0)
		array = 1;
	else
		array = content_size / old_size_of;
	write = marshal_pack_allocation_pack(new_data, array * new_size_of, type, allocation_id, dimensions, dimensions_count);
	add_size = new_size_of - old_size_of;
	if(p->members.has_default)
	{
		if(new_data == old_data)
		{
			for(i = array; i != 0;)
			{
				i--;
				memmove(&write[i * new_size_of], &read[i * old_size_of], old_size_of);
				memcpy(&write[i * new_size_of + old_size_of], &p->members.default_value, add_size);
			}
		}else
		{
			for(i = 0; i < array; i++)
			{
				memcpy(write, read, old_size_of);
				write += old_size_of;
				memcpy(write, &p->members.default_value, add_size);
				write += add_size;
				read += old_size_of;
			}
		}
	}else
	{
		if(new_data == old_data)
		{
			for(i = array; i != 0;)
			{
				i--;
				memmove(&write[i * new_size_of], &read[i * old_size_of], old_size_of);
				memset(&write[i * new_size_of + old_size_of], 0, add_size);
			}
		}else
		{
			for(i = 0; i < array; i++)
			{
				memcpy(write, read, old_size_of);
				write += old_size_of;
				memset(write, 0, add_size);
				write += add_size;
				read += old_size_of;
			}
		}
	}
}



boolean marshal_struct_member_adds(MarshalHandleHeader *h, MarshalTypeID struct_type_id, MarshalStructMember *members)
{
	MarshalAPIStructMemberAddParam params;
	memcpy(&params.members, members, sizeof(MarshalStructMember));
#ifdef MARSHAL_DEBUG
	if(!MARSHAL_TYPE_IS_STRUCT(struct_type_id))
	{
		printf("Marshal Error: you cant add a member to anon struct type.\n");
		return 0;
	}
	if(!marshal_struct_member_debug_validate(&params.members))
		return 0;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
		printf("Marshal Error: you cant add a member to a handle with a static header.\n");
		return 0;
	}
#endif
	params.old_size_of = 0;
	params.new_size_of = 0;
	params.struct_id = struct_type_id;
	marshal_handle_parse_grow_all(h, MARSHAL_BT_STRUCT, marshal_struct_member_add_struct_test_func, marshal_struct_member_add_struct_write_func, &params);
	if(params.new_size_of == 0)
		return FALSE;
	marshal_handle_parse_grow_all(h, MARSHAL_BT_ALLOCATION, marshal_struct_member_add_allocation_test_func, marshal_struct_member_add_allocation_write_func, &params);
	if(params.new_size_of != 0)
	{
		h->flags |= MARSHAL_HF_INVALID_HEADER_SIGNATURE |
					MARSHAL_HF_UPDATED_HEADER |
					MARSHAL_HF_UPDATED_DATA;
	}
	return params.new_size_of != 0;
}

boolean marshal_struct_member_add(MarshalHandleHeader *h, MarshalTypeID id, MarshalTypeID type,
																				uint32 unit,
																				uint32 vector,
																				char *name,
																				char *comment,
																				MarshalStructMemberRange *range,
																				MarshalStructMemberDefaults *default_value)
{
	MarshalStructMember members;
	members.type = type;
	members.unit = unit;
	members.vector = vector;
	members.name = name;
	members.comment = comment;
	if(members.has_default = (default_value != NULL))
		memcpy(&members.default_value, default_value, sizeof(members.default_value));
	if(members.has_range = (range != NULL))
		memcpy(&members.range, range, sizeof(members.range));
	return marshal_struct_member_adds(h, id, &members);
}




typedef struct{
	MarshalStructMember *members;
	size_t old_size;
	size_t offset;
	size_t old_section_size;
	size_t new_section_size;
	uint32 struct_id;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	MarshalConvertParam convert_param;
}MarshalStrucMemberChangeParam;


void marshal_struct_member_redefine_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	MarshalStrucMemberChangeParam *p;
	p = (MarshalStrucMemberChangeParam *)user;
	if(old_data == new_data)
	{
		memmove(&new_data[p->offset + p->new_section_size], &old_data[p->offset + p->old_section_size], p->old_size - (p->offset + p->old_section_size));	
	}else
	{
		memcpy(new_data, old_data, p->offset);
		memcpy(&new_data[p->offset + p->new_section_size], &old_data[p->offset + p->old_section_size], p->old_size - (p->offset + p->old_section_size));
	}
	marshal_member_pack_new(&new_data[p->offset], p->members);
	marshal_struct_pack_size(new_data, p->old_size - p->old_section_size + p->new_section_size);
}

MarshalParseFuncOutput marshal_struct_member_redefine_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalStrucMemberChangeParam *p;
	p = (MarshalStrucMemberChangeParam *)user;
	*add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	if(p->struct_id != MARSHAL_PACK_STRUCT_TYPE_ID_GET(data))
		return MARSHAL_P_NONE;
	*new_size = *add + p->new_section_size - p->old_section_size;
	if(p->new_section_size < p->old_section_size)
		marshal_struct_member_redefine_write_func(data, data, user);
	return MARSHAL_P_FOUND_AND_STOP;
}

void marshal_struct_member_redefine_allocation_write_copy(uint8 *old_data, uint8 *new_data, void *user)
{
	uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], dimensions_count;
	MarshalStrucMemberChangeParam *p;
	MarshalTypeID type;
	MarshalAllocationID allocation_id;
	size_t content_size, gap_size;
	uint i, array_count;
	p = (MarshalStrucMemberChangeParam *)user;
	
	old_data = marshal_pack_allocation_unpack(old_data, &content_size, &type, &allocation_id, dimensions, &dimensions_count);
	array_count = content_size / p->old_size;
	new_data = marshal_pack_allocation_pack(new_data, array_count * (p->old_size + p->new_section_size - p->old_section_size), type, allocation_id, dimensions, dimensions_count);
	memcpy(new_data, old_data, p->offset);
	new_data += p->offset;
	old_data += p->offset;
	gap_size = p->old_size - p->old_section_size;
	for(i = 1; i < array_count; i++)
	{
		p->convert_func(old_data, new_data, &p->convert_param);
		old_data += p->old_section_size;
		new_data += p->new_section_size;
		memcpy(new_data, old_data, gap_size);
		old_data += gap_size;
		new_data += gap_size;
	}
	p->convert_func(old_data, new_data, &p->convert_param);
	old_data += p->old_section_size;
	new_data += p->new_section_size;
	memcpy(new_data, old_data, gap_size - p->offset);
}

void marshal_struct_member_redefine_allocation_write_convert(uint8 *old_data, uint8 *new_data, void *user)
{
	MarshalStrucMemberChangeParam *p;
	MarshalTypeID type;
	uint indirection;
	MarshalAllocationID allocation_id;
	size_t content_size, gap_size;
	uint i, array_count;
	p = (MarshalStrucMemberChangeParam *)user;
	
	old_data = marshal_pack_allocation_unpack(old_data, &content_size, &type, &allocation_id, NULL, NULL);
	array_count = content_size / p->old_size;
	new_data += p->offset;
	old_data += p->offset;
	gap_size = p->old_size - p->old_section_size;
	for(i = 1; i < array_count; i++)
	{
		p->convert_func(old_data, new_data, &p->convert_param);
		old_data += p->old_section_size;
		new_data += p->new_section_size;
		old_data += gap_size;
		new_data += gap_size;
	}
	p->convert_func(old_data, new_data, &p->convert_param);
}

void marshal_struct_member_redefine_allocation_write_expand(uint8 *old_data, uint8 *new_data, void *user)
{
	uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], dimensions_count;
	MarshalStrucMemberChangeParam *p;
	MarshalTypeID type;
	MarshalAllocationID allocation_id;
	size_t content_size;
	uint i = 0, array_count, copy_count;
	p = (MarshalStrucMemberChangeParam *)user;
	
	old_data = marshal_pack_allocation_unpack(old_data, &content_size, &type, &allocation_id, dimensions, &dimensions_count);
	new_data = marshal_pack_allocation_pack(new_data, content_size, type, allocation_id, dimensions, dimensions_count);
	array_count = content_size / p->old_size; 

	old_data += content_size;
	new_data += array_count * (p->old_size + p->new_section_size - p->old_section_size);
	
	old_data -= p->old_size - p->old_section_size - p->offset;
	new_data -= p->old_size - p->old_section_size - p->offset;
	
	array_count--;
	copy_count = 0;
	if(array_count > 1 + p->old_size / (p->new_section_size - p->old_section_size))
	{
		copy_count = array_count - (1 + p->old_size / (p->new_section_size - p->old_section_size));
		memcpy(new_data, old_data, p->old_size - p->old_section_size - p->offset);
		for(i = 0; i < copy_count; i++)
		{
			old_data -= p->old_section_size;
			new_data -= p->new_section_size;
			p->convert_func(old_data, new_data, &p->convert_param);
			old_data -= p->old_size - p->old_section_size;
			new_data -= p->old_size - p->old_section_size; 
			memcpy(new_data, old_data, p->old_size - p->old_section_size);
		}
	}else
		memmove(new_data, old_data, p->old_size - p->old_section_size - p->offset);
	for(; i < array_count; i++)
	{
		old_data -= p->old_section_size;
		new_data -= p->new_section_size;
		p->convert_func(old_data, new_data, &p->convert_param);
		old_data -= p->old_size - p->old_section_size;
		new_data -= p->old_size - p->old_section_size;
		memmove(new_data, old_data, p->old_size - p->old_section_size);
	}
	old_data -= p->old_section_size;
	new_data -= p->new_section_size;
	p->convert_func(old_data, new_data, &p->convert_param);
	new_data -= p->offset;
	old_data -= p->offset;
	memmove(new_data, old_data, p->offset);
}

void marshal_struct_member_redefine_allocation_write_shrink(uint8 *old_data, uint8 *new_data, void *user)
{
	uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], dimensions_count;
	MarshalStrucMemberChangeParam *p;
	MarshalTypeID type;
	uint indirection;
	MarshalAllocationID allocation_id;
	size_t content_size, gap_size;
	uint i, array_count;
	p = (MarshalStrucMemberChangeParam *)user;
	
	old_data = marshal_pack_allocation_unpack(old_data, &content_size, &type, &allocation_id, dimensions, &dimensions_count);
	array_count = content_size / p->old_size;
	new_data = marshal_pack_allocation_pack(new_data, array_count * (p->old_size + p->new_section_size - p->old_section_size), type, allocation_id, dimensions, dimensions_count);

//	memcpy(new_data, old_data, p->offset);
	new_data += p->offset;
	old_data += p->offset;
	gap_size = p->old_size - p->old_section_size;
	for(i = 1; i < array_count; i++)
	{
		p->convert_func(old_data, new_data, &p->convert_param);
		old_data += p->old_section_size;
		new_data += p->new_section_size;
		memmove(new_data, old_data, gap_size);
		old_data += gap_size;
		new_data += gap_size;
	}
	p->convert_func(old_data, new_data, &p->convert_param);
	old_data += p->old_section_size;
	new_data += p->new_section_size;
	memmove(new_data, old_data, gap_size - p->offset);
}

MarshalParseFuncOutput marshal_struct_member_redefine_allocation_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalStrucMemberChangeParam *p;
	size_t array, content_size, folds;
	p = (MarshalStrucMemberChangeParam *)user;
	*add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
	if(p->struct_id != MARSHAL_PACK_ALLOCATION_TYPE_GET(data))
		return MARSHAL_P_NONE;
	content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(data);
	array = content_size / p->old_size; 
	array *= p->old_size + p->new_section_size - p->old_section_size;
	folds = MARSHAL_PACK_ALLOCATION_FOLDS_GET(data);
	*new_size = MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(array, folds);
	if(p->old_section_size >= p->new_section_size)
	{
		if(p->old_section_size == p->new_section_size)
		{
			marshal_struct_member_redefine_allocation_write_convert(data, data, user);
			return MARSHAL_P_NONE;
		}
		marshal_struct_member_redefine_allocation_write_shrink(data, data, user);
	}
	return MARSHAL_P_FOUND_AND_KEEP_GOING;
}

void marshal_struct_member_redefine_allocation_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	if(old_data != new_data)
		marshal_struct_member_redefine_allocation_write_copy(old_data, new_data, user);
	else
		marshal_struct_member_redefine_allocation_write_expand(old_data, new_data, user);
}


typedef struct{
	MarshalTypeID struct_id;
	size_t new_size;
	size_t old_size;
	char *struct_name;
	char *struct_comment;
	MarshalTypeID id;
	uint8 unit;
}MarshalStrucMemberChangeHeader;

MarshalParseFuncOutput marshal_struct_header_redefine_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalStrucMemberChangeHeader *p;
	p = (MarshalStrucMemberChangeHeader *)user;
	*add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	if(p->struct_id != MARSHAL_PACK_STRUCT_TYPE_ID_GET(data))
	{
		*add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
		return MARSHAL_P_NONE;
	}
	*add = p->old_size;
	*new_size = p->new_size;
	return MARSHAL_P_FOUND_AND_STOP;
}

void marshal_struct_header_redefine_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	MarshalStrucMemberChangeHeader *p;
	p = (MarshalStrucMemberChangeHeader *)user;
	size_t old_header_size;
	old_header_size = MARSHAL_STRUCT_HEADER_SIZE(old_data);
	memmove(&new_data[old_header_size + p->new_size - p->old_size], &old_data[old_header_size], p->old_size - old_header_size);
	marshal_struct_pack(new_data, p->struct_id, p->struct_name, p->struct_comment, p->unit);
	marshal_struct_pack_size(new_data, p->new_size);
}

boolean marshal_struct_header_redefine(MarshalHandleHeader *h, MarshalTypeID id, char *struct_name, char *struct_comment, uint8 unit)
{
	MarshalStrucMemberChangeHeader params;
	size_t old_struct_size, old_header_size;
	size_t new_struct_size, new_header_size;
	uint i;
	uint8 *data;

	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_header_redefine operating on a write only handle\n");
#endif 
		return FALSE;
	}

	if((data = marshal_handle_parse_struct_find(h, id)) == NULL)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_header_redefine trying to change non existing structure\n");
#endif 
		return FALSE;
	}
	if(struct_comment != NULL && struct_comment[0] == '\0')
		struct_comment = NULL;

	h->flags |= MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_INVALID_HEADER_SIGNATURE;

	old_struct_size = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	old_header_size = MARSHAL_STRUCT_HEADER_SIZE(data);
	new_header_size = marshal_struct_pack_sizeof(struct_name, struct_comment);
	if(new_header_size == old_header_size)
	{
		marshal_struct_pack(data, id, struct_name, struct_comment, unit);
		marshal_struct_pack_size(data, old_struct_size);
		return TRUE;
	}
	params.new_size = old_struct_size + new_header_size - old_header_size;
	params.old_size = old_struct_size;
	params.struct_id = id;
	if(new_header_size < old_header_size)
	{
		for(i = old_header_size; i < old_struct_size; i++)
			data[new_header_size++] = data[i];
		marshal_struct_pack(data, id, struct_name, struct_comment, unit);
		marshal_struct_pack_size(data, params.new_size);
		marshal_handle_parse_shrink_all(h, MARSHAL_BT_STRUCT, marshal_struct_header_redefine_func, &params);
	}else
	{
		params.struct_name = struct_name;
		params.struct_comment = struct_comment;
		params.unit = unit;
		marshal_handle_parse_grow_all(h, MARSHAL_BT_STRUCT, marshal_struct_header_redefine_func, marshal_struct_header_redefine_write_func, &params);
	}
	return TRUE;
}



boolean marshal_struct_member_redefines(MarshalHandleHeader *h, MarshalTypeID struct_id, uint by_member_id,
																								char *by_name,
																								MarshalStructMember *member)
{
	MarshalStrucMemberChangeParam params;
	
	MarshalStructMember m, old_members;
	size_t pos, add, size_of = 0, size, member_size;
	size_t old_struct_size, old_member_size, member_offset, memory_offset;
	size_t new_struct_size, new_member_size;
	char *n, *c, name_copy[MARSHAL_LIMIT_NAME_SIZE_MAX], comment_copy[MARSHAL_MEMBER_COMMENT_SIZE_MAX], *name_save, *comment_save;

	uint i, j;
	uint8 *data;

	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_member_redefine operating on a write only handle\n");
#endif 
		return FALSE;
	}

	if((data = marshal_handle_parse_struct_find(h, struct_id)) == NULL)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_member_redefine trying to change non existing structure\n");
#endif 
		return FALSE;
	}
	size = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	pos = marshal_struct_unpack(data, &struct_id, &n, &c);
	if(by_name != NULL)
	{
		while(TRUE)
		{
			n = MARSHAL_STRUCT_MEMBER_NAME(&data[pos]);
			for(i = 0; n[i] == by_name[i] && n[i] != '\0'; i++);
			if(n[i] == by_name[i])
				break;
			add = MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
			pos += MARSHAL_STRUCT_MEMBER_SIZE(&data[pos]);
			if(pos >= size)
			{
#ifdef MARSHAL_DEBUG
				printf("Marshal Error: marshal_struct_member_redefine trying to change non existing member\n");
#endif 
				return FALSE;
			}
			size_of += add;
		}
	}else
	{
		for(i = 0; i < by_member_id; i++)
		{
			add = MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
			pos += MARSHAL_STRUCT_MEMBER_SIZE(&data[pos]);
			if(pos >= size)
			{
#ifdef MARSHAL_DEBUG
				printf("Marshal Error: marshal_struct_member_redefine trying to change non existing member\n");
#endif 
				return FALSE;
			}
			size_of += add;
		}
	}
	add = MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
	member_size = marshal_member_unpack(&data[pos], &m.type, &m.vector, &m.name, &m.unit, NULL, NULL, &m.comment);
	memory_offset = size_of;
	member_offset = pos;
	old_members = m;
	old_member_size = member_size;
	pos += member_size;
	size_of += add;
	size_of += marshal_member_skip_to_end(&data[pos], size - pos);

	params.members = member;
	name_save = member->name;
	for(i = 0; i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1 && member->name[i] != '\0'; i++);
	memcpy(name_copy, member->name, i);
	name_copy[i] = '\0';
	member->name = name_copy;

	comment_save = member->comment;
	if(comment_save != NULL)
	{
		for(i = 0; i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1 && member->comment[i] != '\0'; i++);
		memcpy(comment_copy, member->comment, i);
		comment_copy[i] = '\0';
		member->comment = comment_copy;
	}
	h->flags |= MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
	new_member_size = marshal_member_pack_sizeof_new(params.members);
	if(old_member_size == new_member_size)
	{
		if(new_member_size != marshal_member_pack_new(&data[member_offset], params.members))
			marshal_member_pack_new(&data[member_offset], params.members);
	}
	else
	{
		params.struct_id = struct_id;
		params.old_size = size;
		params.offset = member_offset;
		params.old_section_size = old_member_size;
		params.new_section_size = new_member_size;
		if(old_member_size > new_member_size)
			marshal_handle_parse_shrink_all(h, MARSHAL_BT_STRUCT, marshal_struct_member_redefine_test_func, &params);
		else
			marshal_handle_parse_grow_all(h, MARSHAL_BT_STRUCT, marshal_struct_member_redefine_test_func, marshal_struct_member_redefine_write_func, &params);
	}
	if(m.type == member->type && m.vector == member->vector)
		return TRUE;
	member->name = name_save;
	member->comment = comment_save;
	h->flags |= MARSHAL_HF_UPDATED_DATA;
	params.old_size = size_of;
	params.offset = memory_offset;
	if(MARSHAL_TYPE_IS_POINTER(old_members.type))
		params.old_section_size = sizeof(MarshalAllocationID) * old_members.vector;
	else
		params.old_section_size = marshal_type_sizeof(h, old_members.type) * old_members.vector;

	if(MARSHAL_TYPE_IS_POINTER(member->type))
		params.new_section_size = sizeof(MarshalAllocationID) * member->vector;
	else
		params.new_section_size = marshal_type_sizeof(h, member->type) * member->vector;
	params.convert_param.padding = 0;
	params.convert_func = marshal_convert_func_get(h, h, old_members.type,  old_members.vector, member->type, member->vector, &params.convert_param);
	if(params.old_section_size < params.new_section_size)
	{
		marshal_handle_parse_grow_all(h, MARSHAL_BT_ALLOCATION, marshal_struct_member_redefine_allocation_test_func, marshal_struct_member_redefine_allocation_write_func, &params);
	}else
	{
		marshal_handle_parse_shrink_all(h, MARSHAL_BT_ALLOCATION, marshal_struct_member_redefine_allocation_test_func, &params);
	}
	return TRUE;
}

boolean marshal_struct_member_redefine(MarshalHandleHeader *h, MarshalTypeID struct_id, uint by_member_id,
																						char *by_name,
																						MarshalTypeID type,
																						uint32 unit,
																						uint32 vector,
																						char *name,
																						char *comment,
																						MarshalStructMemberRange *range,
																						MarshalStructMemberDefaults *default_value)
{
	MarshalStructMember member;
	member.type= type;
	member.unit = unit;
	member.vector = vector;
	member.name = name;
	member.comment = comment;
	if(member.has_range = range != NULL)
		member.range = *range;
	if(member.has_default = default_value != NULL)
		member.default_value = *default_value;
	return marshal_struct_member_redefines(h, struct_id, by_member_id, by_name, &member);
}


MarshalParseFuncOutput marshal_struct_member_delete_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalStrucMemberChangeParam *p;
	p = (MarshalStrucMemberChangeParam *)user;
	*add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	if(p->struct_id != MARSHAL_PACK_STRUCT_TYPE_ID_GET(data))
		return MARSHAL_P_NONE;
	marshal_struct_pack_size(data, p->new_section_size);
	*new_size = p->new_section_size;
	return MARSHAL_P_FOUND_AND_STOP;
}


MarshalParseFuncOutput marshal_struct_member_delete_allocation_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalStrucMemberChangeParam *p;
	size_t i, array, content_size, folds, read_add, write_add, move_counter;
	uint8 *read, *write;
	p = (MarshalStrucMemberChangeParam *)user;
	*add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
	if(p->struct_id != MARSHAL_PACK_ALLOCATION_TYPE_GET(data))
		return MARSHAL_P_NONE;
	content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(data);
	array = content_size / p->old_size;
	content_size = array * (p->old_size - p->old_section_size);
	folds = MARSHAL_PACK_ALLOCATION_FOLDS_GET(data);
	*new_size = MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(content_size, folds);
	marshal_pack_allocation_pack_size_only(data, content_size);
	data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(data);
	read_add = p->old_size;
	write_add = p->old_size - p->old_section_size;
	read = &data[p->offset + p->old_section_size];
	write = &data[p->offset];
	move_counter = array;
	if(move_counter > 1 + p->old_size / p->old_section_size)
		move_counter = 1 + p->old_size / p->old_section_size;
	for(i = 1; i < move_counter; i++)
	{
		memmove(write, read, write_add);
		write += write_add;
		read += read_add;
	}
	for(; i < array; i++)
	{
		memcpy(write, read, write_add);
		write += write_add;
		read += read_add;
	}
	memmove(write, read, read_add - p->offset - p->old_section_size);

	return MARSHAL_P_FOUND_AND_KEEP_GOING;
}



boolean marshal_struct_member_remove(MarshalHandleHeader *h, MarshalTypeID struct_id, uint by_member_id, char *by_name)
{
	MarshalStrucMemberChangeParam params;

	MarshalStructMember m, old_members;
	size_t pos, add, size_of = 0, size, member_size;
	size_t old_struct_size, old_member_size, member_offset, memory_offset;
	size_t new_struct_size, new_member_size;
	char *n, *c, name_copy[MARSHAL_LIMIT_NAME_SIZE_MAX], comment_copy[MARSHAL_MEMBER_COMMENT_SIZE_MAX], *name_save, *comment_save;

	uint i, j;
	uint8 *data;

	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_member_redefine operating on a write only handle\n");
#endif 
		return FALSE;
	}

	if((data = marshal_handle_parse_struct_find(h, struct_id)) == NULL)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_member_redefine trying to change non existing structure\n");
#endif 
		return FALSE;
	}
	size = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	pos = marshal_struct_unpack(data, &struct_id, &n, &c);
	if(by_name != NULL)
	{
		while(TRUE)
		{
			n = MARSHAL_STRUCT_MEMBER_NAME(&data[pos]);
			for(i = 0; n[i] == by_name[i] && n[i] != '\0'; i++);
			if(n[i] == by_name[i])
				break;
			add = MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
			pos += MARSHAL_STRUCT_MEMBER_SIZE(&data[pos]);
			if(pos >= size)
			{
#ifdef MARSHAL_DEBUG
				printf("Marshal Error: marshal_struct_member_redefine trying to change non existing member\n");
#endif 
				return FALSE;
			}
			size_of += add;
		}
	} else
	{
		for(i = 0; i < by_member_id; i++)
		{
			add = MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
			pos += MARSHAL_STRUCT_MEMBER_SIZE(&data[pos]);
			if(pos >= size)
			{
#ifdef MARSHAL_DEBUG
				printf("Marshal Error: marshal_struct_member_redefine trying to change non existing member\n");
#endif 
				return FALSE;
			}
			size_of += add;
		}
	}
	params.offset = size_of;
	add = MARSHAL_STRUCT_MEMBER_SIZE(&data[pos]);
	params.old_section_size = MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
	params.old_size = params.old_section_size + size_of + marshal_member_skip_to_end(&data[pos + add], size - pos - add);
	memmove(&data[pos], &data[pos + add], size - pos - add);
	params.new_section_size = size - add;
	params.struct_id = struct_id;
	marshal_handle_parse_shrink_all(h, MARSHAL_BT_STRUCT, marshal_struct_member_delete_test_func, &params);
	marshal_handle_parse_shrink_all(h, MARSHAL_BT_ALLOCATION, marshal_struct_member_delete_allocation_test_func, &params);
	return TRUE;
}



MarshalTypeID marshal_header_read_internal(uint8 *data, char **struct_name, char **struct_comment, uint8 *unit, size_t *size_of, uint *member_count)
{
	MarshalTypeID id;
	size_t pos, add, size_of2 = 0, size, alignment, alignment_max = 0;
	uint i, j;
	if(struct_name != NULL)
		*struct_name = &data[MARSHAL_STRUCT_NAME_OFFSET];
	if(struct_comment != NULL)
	{
		for(size = MARSHAL_STRUCT_NAME_OFFSET; data[size] != '\0'; size++);
		size++;
		if(data[0] & (1 << 4))
			*struct_comment = &data[size];
		else
			*struct_comment = "";
	}
	if(unit != NULL)
		*unit = data[3];
	id = ((MarshalTypeID)data[1]) | (((MarshalTypeID)data[2]) << 8);
	if(size_of != NULL || member_count != NULL)
	{
		size = MARSHAL_PACK_STRUCT_SIZE_GET(data);
		pos = MARSHAL_STRUCT_HEADER_SIZE(data);

		for(i = 0; pos < size; i++)
		{
			size_of2 += MARSHAL_STRUCT_MEMBER_SIZE_OF(&data[pos]);
			pos += MARSHAL_STRUCT_MEMBER_SIZE(&data[pos]);
		}
		if(size_of != NULL)
			*size_of = size_of2;
		if(member_count != NULL)
			*member_count = i;
	}
	return id;
}

boolean marshal_struct_get(MarshalHandleHeader *h, MarshalTypeID id, char **struct_name, char **struct_comment, uint8 *struct_unit, size_t *size_of, uint *member_count, uint8 **member_handle)
{
	size_t offset = 0;
	uint8 *data;
	if((data = marshal_handle_parse_struct_find(h, id)) == NULL)
		return FALSE;
	if(member_handle != NULL)
		*member_handle = data;
	marshal_header_read_internal(data, struct_name, struct_comment, struct_unit, size_of, member_count);
	return TRUE;
}

MarshalTypeID marshal_struct_iterator(MarshalHandleHeader *h, size_t *offset, char **struct_name, char **struct_comment, size_t *size_of, uint8 *struct_unit, uint *member_count, MarshalStructMembersHandle *member_handle)
{
	size_t size;
	uint8 *data;
	data = marshal_handle_memory_find(h, MARSHAL_BT_STRUCT, *offset, &size);
 	if(data == 0)
		return 0;
	if(member_handle != NULL)
		*member_handle = data;
	*offset +=  MARSHAL_PACK_STRUCT_SIZE_GET(data);
	return marshal_header_read_internal(data, struct_name, struct_comment, struct_unit, size_of, member_count);
}

void marshal_struct_members(uint8 *member_handle, MarshalStructMember *members, uint member_buffer_size, uint member_buffer_start)
{
	uint i;
	size_t pos = 0, size;
	size = MARSHAL_PACK_STRUCT_SIZE_GET(member_handle);
	pos = MARSHAL_STRUCT_HEADER_SIZE(member_handle);
	for(i = 0; i < member_buffer_start && pos < size; i++)
		pos += MARSHAL_STRUCT_MEMBER_SIZE(&member_handle[pos]);
	for(i = 0; pos < size && i < member_buffer_size; i++)
	{

		pos += marshal_member_unpack_new(&member_handle[pos], members);
		members++;
	}
}


MarshalParseFuncOutput marshal_struct_delete_reference_to_type_test_func(uint8 *data, size_t *add, void *user)
{
	size_t i, size, size_of;
	uint8 *end;
	uint32 type;
	type = *(uint32 *)user;
	*add = size = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	end = data + size;
	for(data += MARSHAL_STRUCT_HEADER_SIZE(data); data < end; data += MARSHAL_STRUCT_MEMBER_SIZE(data))
	{
		if(*data & (1 << MARSHAL_MPEB_TYPE_EXPANDED))
		{
			if(((uint32 *)user)[0] == ((uint32)data[MARSHAL_MPLO_TYPE] | ((uint32)data[MARSHAL_MPLO_TYPE + 1] << 8)))
			{
				data[MARSHAL_MPLO_TYPE] = ((uint32 *)user)[1];
				data[MARSHAL_MPLO_TYPE + 1] = 0;
			}
		}else
		{
			if(((uint32 *)user)[0] == (uint32)data[MARSHAL_MPLO_TYPE])
				data[MARSHAL_MPLO_TYPE] = ((uint32 *)user)[1];
		}
	}
	return MARSHAL_P_NONE;
}

void marshal_struct_replace_reference_to_type(MarshalHandleHeader *h, MarshalTypeID id, MarshalTypeID replacement)
{
	uint32 types[2];
	types[0] = id;
	types[1] = replacement;
	marshal_handle_parse_erase_all(h, MARSHAL_BT_STRUCT, marshal_struct_delete_reference_to_type_test_func, &types);
}


MarshalParseFuncOutput marshal_struct_destroy_test_func(uint8 *data, size_t *add, void *user)
{
	*add = MARSHAL_PACK_ENUM_SIZE_GET(data);
	if((*(MarshalTypeID *)user) == (((MarshalTypeID)data[1] << 2) | ((MarshalTypeID)data[0] >> 7)))
		return MARSHAL_P_FOUND_AND_STOP;
	return MARSHAL_P_NONE;
}

void marshal_struct_destroy(MarshalHandleHeader *h, MarshalTypeID id)
{
	uint32 type;
	if(h->flags & MARSHAL_HF_STATIC_HEADER)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_struct_destroy operating on a write only handle\n");
#endif 
		return;
	}
	type = id - MARSHAL_TYPE_CUSTOM_ID_START;
	marshal_handle_parse_erase_all(h, MARSHAL_BT_STRUCT, marshal_struct_destroy_test_func, &type);
	marshal_struct_replace_reference_to_type(h, id, MARSHAL_TYPE_UINT32);
	marshal_union_delete_reference_to_type(h, id);
	marshal_allocation_delete_reference_to_type(h, id);
	h->flags |= MARSHAL_HF_UPDATED_HEADER | MARSHAL_HF_UPDATED_DATA | MARSHAL_HF_INVALID_HEADER_SIGNATURE;
}