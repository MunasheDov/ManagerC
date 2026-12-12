
#include <string.h>
#include "forge.h"
#include "marshal.h"

#ifdef DEPRECATED

boolean marshal_transform_work_order_struct(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTypeID from_type, MarshalTypeID to_type, MarshalTransformWorkOrder table[256], uint *table_used)
{
	uint8 *from_data, *to_data, *to_data_start,  *from_end, *to_end, *from_d, *to_d;
	MarshalTypeID from_type_member, to_type_member;
	char *from_name, *to_name;
	uint i, from_indirection, to_indirection, table_slot;
	size_t from_size_of, to_size_of, from_pos, to_pos;
	boolean match_found = FALSE;
	for(i = 0; i < *table_used && table[i].from_type != from_type && table[i].to_type != to_type; i++);
	if(i != *table_used)
		return FALSE;	
	if((from_data = marshal_handle_parse_struct_find(from, from_type)) == NULL)
		return FALSE;
	if((to_data = marshal_handle_parse_struct_find(to, to_type)) == NULL)
		return FALSE;
	to_data_start = to_data + MARSHAL_STRUCT_HEADER_SIZE(to_data);
	from_end = from_data + MARSHAL_PACK_STRUCT_SIZE_GET(from_data);
	to_end = to_data + MARSHAL_PACK_STRUCT_SIZE_GET(to_data);
	table_slot = (*table_used)++;
	table[table_slot].from_type = from_type;
	table[table_slot].to_type = to_type;
	for(from_data += MARSHAL_STRUCT_HEADER_SIZE(from_data); from_data < from_end;)
	{
		from_name = &from_data[MARSHAL_MPLO_NAME_START];
		from_data += marshal_member_unpack_limited(from_data, &from_type_member, &from_size_of);	
		
		if(!match_found || MARSHAL_TYPE_IS_STRUCT(from_type_member))
		{
			for(to_data = to_data_start; to_data < to_end;)
			{
				to_name = &to_data[MARSHAL_MPLO_NAME_START];
				to_data += marshal_member_unpack_limited(to_data, &to_type_member, &to_size_of);
				if(!match_found || MARSHAL_TYPE_IS_STRUCT(to_type_member))
				{
					for(i = 0; to_name[i] != '\0' && to_name[i] == from_name[i]; i++);
					if(to_name[i] == from_name[i])
					{
						if(from_type_member == MARSHAL_TYPE_POINTER_NUMBER || MARSHAL_TYPE_IS_UNION(from_type_member) ||
						   to_type_member == MARSHAL_TYPE_POINTER_NUMBER || MARSHAL_TYPE_IS_UNION(to_type_member) ||
							MARSHAL_TYPES_ARE_CONVERTABLE(from_type_member, to_type_member))
							match_found = TRUE;

						if(MARSHAL_TYPE_IS_STRUCT(from_type_member) && MARSHAL_TYPE_IS_STRUCT(to_type_member))
							if(marshal_transform_work_order_struct(from, to, from_type_member, to_type_member, table, table_used))
								match_found = TRUE;
						break;
					}
				}
			}
		}
	}
	if(!match_found)
		table[table_slot] = table[--(*table_used)];
	return match_found;
}

void marshal_transform_work_order(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTransformWorkOrder table[256], uint *table_used, MarshalTypeID from_type, MarshalTypeID to_type)
{
	uint8 *from_d, *to_d;
	size_t from_size_of, to_size_of, from_pos, to_pos;
	char *from_name, *to_name;
	uint i;
	marshal_transform_work_order_struct(from, to, MARSHAL_TYPE_ROOT_STRUCT, MARSHAL_TYPE_ROOT_STRUCT, table, table_used);
	for(from_pos = 0; (from_d = marshal_handle_memory_find(from, MARSHAL_BT_STRUCT, from_pos, &from_size_of)) != NULL; from_pos += MARSHAL_PACK_STRUCT_SIZE_GET(from_d))
	{
		from_name = &from_d[MARSHAL_STRUCT_NAME_OFFSET];
		for(to_pos = 0; (to_d = marshal_handle_memory_find(to, MARSHAL_BT_STRUCT, to_pos, &to_size_of)) != NULL; to_pos += MARSHAL_PACK_STRUCT_SIZE_GET(to_d))
		{
			to_name = &to_d[MARSHAL_STRUCT_NAME_OFFSET];
			for(i = 0; to_name[i] != '\0' && to_name[i] == from_name[i]; i++);
			if(to_name[i] == from_name[i])
				marshal_transform_work_order_struct(from, to, MARSHAL_PACK_STRUCT_TYPE_ID_GET(from_d), MARSHAL_PACK_STRUCT_TYPE_ID_GET(to_d), table, table_used);
		}
	}
}
/*
			
*/


void marshal_transform_work_order_pack(MarshalTransformWorkOrder *table, uint8 *buffer, uint instructuion_length)
{
	buffer[0] = (table->from_type - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
	buffer[1] = (table->to_type - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
	buffer[2] = instructuion_length & 0xFF;
	buffer[3] = (instructuion_length >> 8) & 0xFF;
}

uint marshal_transform_work_order_find(MarshalTypeID from_type, MarshalTypeID to_type, uint8 *instructuions, uint instructuion_length)
{
	uint i;
	uint8 f, t;
	f = (from_type - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
	t = (to_type - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
	for(i = 0; i < instructuion_length; i += 4 + (uint)(instructuions[i + 2]) + ((uint)(instructuions[i + 3]) << 8))
		if(instructuions[i] == f && instructuions[i + 1] == t)
			return i + 4;
	return ~0;
}

#endif