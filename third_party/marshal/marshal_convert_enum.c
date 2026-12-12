#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

void marshal_convert_enum_marshal_marshal_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type)
{
	uint8 *from_descriptor, *to_descriptor;
	char *name;
	uint i, orderd_from_limit;
	if((from_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
	{
		from_descriptor = marshal_handle_parse_enum_find(from, from_type);
		orderd_from_limit = MARSHAL_PACK_ENUM_COUNT_GET(from_descriptor);
		if((to_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				if(orderd_from_limit > read[i])
				{
					name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
					write[i] = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
				}else
					write[i] = 0;
			}
				
		}else
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				if(orderd_from_limit > read[i])
				{
					name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
					write[i] = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
				}else
					write[i] = 0;
			}

		}
	}else
	{
		from_descriptor = marshal_handle_parse_enum_find(from, from_type);
		if((to_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
				write[i] = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
			}
				
		}else
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
				write[i] = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
			}
		}
	}
}


void marshal_convert_enum_marshal_memory_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, int *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type)
{
	uint8 *from_descriptor, *to_descriptor;
	int64 to_array[256], from_array[256];
	char *name;
	uint i, orderd_from_limit, orderd_to_limit, to_array_length, from_array_length, output;
	from_descriptor = marshal_handle_parse_enum_find(from, from_type);
	to_descriptor = marshal_handle_parse_enum_find(to, to_type);
	orderd_from_limit = MARSHAL_PACK_ENUM_COUNT_GET(from_descriptor);
	orderd_to_limit = MARSHAL_PACK_ENUM_COUNT_GET(to_descriptor);
	for(i = 0; i < array; i++)
	{
		if(orderd_from_limit > read[i])
		{
			name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
			output = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
			if(output == ~0)
			{
				if(read[i] < orderd_to_limit)
					write[i] = read[i];
				else
					write[i] = 0;
			}else
				write[i] = output;
		}else
			write[i] = 0;
	}	
}

void marshal_convert_enum_memory_marshal_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, int *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type)
{
	uint8 *from_descriptor, *to_descriptor;
	int64 to_array[256], from_array[256];
	char *name;
	uint i, orderd_from_limit, orderd_to_limit, to_array_length, from_array_length, output, slot;
	from_descriptor = marshal_handle_parse_enum_find(from, from_type);
	to_descriptor = marshal_handle_parse_enum_find(to, to_type);
	orderd_from_limit = MARSHAL_PACK_ENUM_COUNT_GET(from_descriptor);
	orderd_to_limit = MARSHAL_PACK_ENUM_COUNT_GET(to_descriptor);
	for(i = 0; i < array; i++)
	{
		if(orderd_from_limit > read[i])
		{
			slot = marshal_pack_enum_value_typed_to_slot_get(from_descriptor, &read[i], MARSHAL_TYPE_INT32);
			name = marshal_pack_enum_enum_get(from_descriptor, slot);
			output = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
			if(output == ~0)
			{
				if(slot < orderd_to_limit)
					write[i] = slot;
				else
					write[i] = 0;
			}else
				write[i] = output;
		}else
			write[i] = 0;
	}	
}

void marshal_convert_enum_memory_memory_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, int *read, int *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type)
{
	uint8 *from_descriptor, *to_descriptor;
	int64 to_array[256], from_array[256];
	char *name;
	uint i, j, orderd_from_limit, to_array_length, from_array_length, output, slot;
	if((from_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
	{
		from_descriptor = marshal_handle_parse_enum_find(from, from_type);
		orderd_from_limit = MARSHAL_PACK_ENUM_COUNT_GET(from_descriptor);
		if((to_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				if(orderd_from_limit > read[i])
				{
					name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
					output = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
					if(output >= 256)	
						write[i] = 0;
					else
						write[i] = output;
				}else
					write[i] = 0;
			}
				
		}else
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				if(orderd_from_limit > read[i])
				{
					name = marshal_pack_enum_enum_get(from_descriptor, read[i]);
					output = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
					if(output >= 256)	
						write[i] = 0;
					else
						marshal_pack_enum_slot_to_value_typed_get(from_descriptor, output, &write[i], MARSHAL_TYPE_INT32);
				}else
					write[i] = to_array[0];
			}

		}
	}else
	{
		from_descriptor = marshal_handle_parse_enum_find(from, from_type);	
		from_array_length = MARSHAL_PACK_ENUM_COUNT_GET(from_descriptor);

		if((to_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				slot = marshal_pack_enum_value_typed_to_slot_get(from_descriptor, &read[i], MARSHAL_TYPE_INT32);
				if(slot != ~0)
				{
					name = marshal_pack_enum_enum_get(from_descriptor, slot);
					output = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
					if(output > 256)
						output = 0;
					write[i] = output;
				}else
					write[i] = 0;
			}				
		}else
		{
			to_descriptor = marshal_handle_parse_enum_find(to, to_type);
			for(i = 0; i < array; i++)
			{
				slot = marshal_pack_enum_value_typed_to_slot_get(from_descriptor, &read[i], MARSHAL_TYPE_INT32);
				if(slot != ~0)
				{
					name = marshal_pack_enum_enum_get(from_descriptor, slot);
					output = marshal_pack_enum_enum_slot_lookup(to_descriptor, name);
					if(output >= 256)	
						write[i] = 0;
					else
						marshal_pack_enum_slot_to_value_typed_get(from_descriptor, output, &write[i], MARSHAL_TYPE_INT32);
				}else
					write[i] = 0;
			}
		}
	}
}


void marshal_convert_enum_enum_to_value(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type, boolean from_memory)
{
	
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	uint8 *from_descriptor, *to_descriptor;
	int64 value;
	MarshalConvertParam param;
	char *name;
	uint i; 
	if(!from_memory && 
	   (from_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD &&
	   (from_descriptor = marshal_handle_parse_enum_find(from, from_type)) != NULL)
	{
		marshal_pack_enum_id_value_array_lookup(from_descriptor, read, array, write, to_type);
	}else
	{
		if(from_memory)
			marshal_generated_conversion_read(read, write, (uint8)((MARSHAL_TYPE_UINT32 << 4) | to_type), array);
		else
			marshal_generated_conversion_read(read, write, (uint8)((MARSHAL_TYPE_UINT8 << 4) | to_type), array);			
	}
}

void marshal_convert_enum_value_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type)
{
	
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	uint8 *from_descriptor, *to_descriptor;
	int64 value;
	MarshalConvertParam param;
	char *name;
	uint i; 
	if((from_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD &&
	   (from_descriptor = marshal_handle_parse_enum_find(from, from_type)) != NULL)
	{
		marshal_pack_enum_id_value_array_lookup(from_descriptor, read, array, write, to_type);
	}else
	{
		marshal_generated_conversion_read(read, write, (uint8)((from_type << 4) | MARSHAL_TYPE_UINT8), array);
	}
}
