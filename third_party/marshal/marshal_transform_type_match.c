
#include <string.h>
#include "forge.h"
#include "marshal.h"


#ifdef DEPRECATED

// FIX ME this function needs a vector!

boolean marshal_transform_type_match_union_type_lookup(MarshalHandleHeader *union_handle, int32 select, MarshalTypeID *type_in_out, uint *indirection_out, uint32 *vector_out)
{
	uint8 *data, *end, *d, *dummy;
	size_t size_of, alignment_minus_one;
	char *name, *comment;
	void *default_value;
	uint32 unit, size_of32;
	if((data = marshal_handle_parse_union_find(union_handle, *type_in_out)) == NULL)
		return FALSE;
	end = data + (MARSHAL_PACK_STRUCT_SIZE_GET(data));
	for(data += MARSHAL_STRUCT_HEADER_SIZE(data); data < end; data += size_of32)
	{
		if(data[MARSHAL_MPLO_DATA_SIZE_EXPANDED] & (1 << 3))
		{
			size_of32 = (((uint32)data[MARSHAL_MPLO_SIZE_START]) | (((uint32)data[MARSHAL_MPLO_SIZE_UNIT]) << 8)) + 1;
			for(d = data + MARSHAL_MPLO_NAME_START; *d != '\0'; d++);
			d++;
	#ifdef MARSHAL_PACK_STRING_NAME_OPTIMIZATION
			if(d < data + MARSHAL_MPLO_NAME_START + 4)
				d = data + MARSHAL_MPLO_NAME_START + 4;	
	#endif
			if(data[MARSHAL_MPLO_UNIT_EXPANDED] & 1 << 4)
				memcpy(&unit, d, sizeof(uint32));
			else
				unit = (uint32)*d;
		}else
		{
			size_of32 = ((uint32)data[MARSHAL_MPLO_SIZE_START]) + 1;
			if(data[MARSHAL_MPLO_UNIT_EXPANDED] & 1 << 4)
			{
				for(d = data + MARSHAL_MPLO_NAME_START; *d != '\0'; d++);
				d++;
	#ifdef MARSHAL_PACK_STRING_NAME_OPTIMIZATION
				if(d < data + MARSHAL_MPLO_NAME_START + 4)
					d = data + MARSHAL_MPLO_NAME_START + 4;	
	#endif
				unit = (uint32)data[MARSHAL_MPLO_SIZE_UNIT] | ((uint32)*d << 8) | ((uint32)d[1] << 16) | ((uint32)d[2] << 24);
			}else
				unit = (uint32)data[MARSHAL_MPLO_SIZE_UNIT];

		}
		if(unit == select)
		{
			marshal_member_unpack(data, type_in_out, vector_out, &name, &unit, &default_value, &comment);
			return TRUE;
		}
	}
}

boolean marshal_transform_type_match_union(MarshalHandleHeader *union_handle, MarshalTypeID *union_type, MarshalHandleHeader *matching_handle, MarshalTypeID matching_type, uint32 *indirection, int32 *select, boolean match_to)
{
	MarshalStructMember members[256];
	char *name, *n;
	uint member_count;
	uint i, j;
//	marshal_union_get(union_handle, *union_type, NULL, NULL, NULL, &member_count, members, 256, 0);
	member_count = 0;
	if(matching_type == MARSHAL_TYPE_POINTER_NUMBER)
		return TRUE;
	if(matching_type < MARSHAL_TYPE_END_OF_KNOWN)
	{
		for(i = 0; i < member_count; i++)
		{
			if(members[i].type == matching_type)
			{
				*union_type = matching_type;
				*select = (int32)members[i].unit;
				return TRUE;
			}
		}		
	}else
	{
		n = marshal_type_name(matching_handle, matching_type);
		for(i = 0; i < member_count; i++)
		{
			if(members[i].type >= MARSHAL_TYPE_CUSTOM_ID_START &&
			   (members[i].type & MARSHAL_TYPE_CUSTOM_ID_MASK) == (matching_type & MARSHAL_TYPE_CUSTOM_ID_MASK))
			{
				name = marshal_type_name(union_handle, members[i].type);
				for(j = 0; n[j] != '\0' && n[j] == name[j]; j++)
				if(n[j] == name[j])
				{
					*select = (int32)members[i].unit;
					*union_type = members[i].type;
					return TRUE;
				}
			}
		}
	}
	return FALSE;
}

void marshal_transform_type_match_write_select(uint8 **instructions,
														MarshalMemoryLayout *layout_unaligned,
														uint32 selection)
{
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	MarshalTypeID type_type;
	uint32 type_offset;

	memcpy(&type_offset, &layout_unaligned->type_offset, sizeof(uint32));
	if(type_offset != ~0)
	{
		*instructions += marshal_transform_execute_header_pack(*instructions, MARSHAL_TIS_MEMCPY_FROM_INSTRUCTIONS, 0, type_offset, marshal_type_size[layout_unaligned->type_type], 0, NULL);		
		if(layout_unaligned->type_type != MARSHAL_TYPE_INT32)
		{
			convert_func = marshal_generated_lookup_table[(layout_unaligned->type_type << 4) | MARSHAL_TYPE_INT32];
			convert_func(&selection, *instructions, NULL);
			*instructions += marshal_type_size[layout_unaligned->type_type];
		}else
		{
			memcpy(*instructions, &selection, sizeof(int32));
			*instructions += sizeof(int32);
		}
	}

}

boolean marshal_transform_type_match(uint8 **instructions,
									MarshalHandleHeader *from, 
									MarshalHandleHeader *to, 
									MarshalTypeID container_type, 
									MarshalTypeID *from_type, 
									MarshalTypeID *to_type, 
									uint32 *from_indirection, 
									uint32 *to_indirection,
									uint8 *comment_to)
{
	uint32 select;
	boolean matching = TRUE;
	if(MARSHAL_TYPE_IS_UNION(*from_type))
	{
		if(MARSHAL_TYPE_IS_UNION(*to_type))
			return TRUE;
		return marshal_transform_type_match_union(from, from_type, to, *to_type, from_indirection, &select, FALSE);
	}else if(MARSHAL_TYPE_IS_UNION(*to_type))
	{
		matching = marshal_transform_type_match_union(to, to_type, from, *from_type, to_indirection, &select,FALSE);
		if(matching)
			marshal_transform_type_match_write_select(instructions, comment_to, select);
	}else
	{
		if(*to_type == MARSHAL_TYPE_POINTER_NUMBER)
		{
			*to_type = *from_type;
			return TRUE;
		}
		return MARSHAL_TYPES_ARE_CONVERTABLE(*from_type, *to_type);
	}
	return matching;
}

#endif