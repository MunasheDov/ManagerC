#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRICATED


typedef struct{
	char *enum_name;
	uint32 enum_id;
	char **names;
	int64 *values;
	uint count;
	size_t size;
}MarshalEnumCreateParam;

MarshalParseFuncCommand marshal_enum_count_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	((MarshalEnumCreateParam *)user)->enum_id += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_enum_create_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	*new_size = ((MarshalEnumCreateParam *)user)->size;
	return MARSHAL_PFC_INSERT_BEFORE;
}

size_t marshal_enum_create_write_func(uint8 *buffer, uint8 *prev_buffer, void *user)
{
	MarshalEnumCreateParam *p;
	size_t offset;
	uint i, type;
	uint8 uint8_type;
	int8 int8_type;
	int16 int16_type;
	uint16 uint16_type;
	int32 int32_type;
	uint32 uint32_type;
	int64 int64_type;
	p = user;
	
	if(p->values != NULL)
	{
		uint64 min = 0, max = 0;
		type = 0;
		for(i = 0; i < p->count; i++)
		{
			if(p->values[i] < min)
				min = p->values[i];
			if(p->values[i] > max)
				max = p->values[i];
		}
		
		if(min < 0)
		{
			if(min >= -128 && max <= 127)
				type = MARSHAL_TYPE_INT8;
			else if(min >= -32768 && max <= 32767)
				type = MARSHAL_TYPE_INT16;
			else if(min >= -(int64)2147483648 && max <= 2147483647)
				type = MARSHAL_TYPE_INT32;
			else
				type = MARSHAL_TYPE_INT64;			
		}else
		{
			if(max < 256)
				type = MARSHAL_TYPE_UINT8;
			else if(max < 256 * 256)
				type = MARSHAL_TYPE_UINT16;
			else if(max < 256 * 256 * 256 * 256)
				type = MARSHAL_TYPE_UINT32;
			else
				type = MARSHAL_TYPE_INT64;			
		}
		offset = marshal_enum_pack_header(buffer, p->enum_name, p->count, FALSE, type);
		switch(type)
		{
			case MARSHAL_TYPE_INT8 :
				for(i = 0; i < p->count; i++)
				{
					int8_type = (int8)p->values[i];
					memcpy(&buffer[offset], &int8_type, sizeof(int8));
					offset += sizeof(int8);
				}
			break;
			case MARSHAL_TYPE_INT16 :
				for(i = 0; i < p->count; i++)
				{
					int16_type = (int16)p->values[i];
					memcpy(&buffer[offset], &int16_type, sizeof(int16));
					offset += sizeof(int16);
				}
			break;
			case MARSHAL_TYPE_INT32 :
				for(i = 0; i < p->count; i++)
				{
					int32_type = (int32)p->values[i];
					memcpy(&buffer[offset], &int32_type, sizeof(int32));
					offset += sizeof(int32);
				}
			break;
			case MARSHAL_TYPE_INT64 :
				for(i = 0; i < p->count; i++)
				{
					int64_type = (int64)p->values[i];
					memcpy(&buffer[offset], &int64_type, sizeof(int64));
					offset += sizeof(int64);
				}
			break;
			case MARSHAL_TYPE_UINT8 :
				for(i = 0; i < p->count; i++)
				{
					uint8_type = (uint8)p->values[i];
					memcpy(&buffer[offset], &uint8_type, sizeof(uint8));
					offset += sizeof(uint8);
				}
			break;
			case MARSHAL_TYPE_UINT16 :
				for(i = 0; i < p->count; i++)
				{
					uint16_type = (uint16)p->values[i];
					memcpy(&buffer[offset], &uint16_type, sizeof(uint16));
					offset += sizeof(uint16);
				}
			break;
			case MARSHAL_TYPE_UINT32 :
				for(i = 0; i < p->count; i++)
				{
					uint32_type = (uint32)p->values[i];
					memcpy(&buffer[offset], &uint32_type, sizeof(uint32));
					offset += sizeof(uint32);
				}
			break;
		}
		for(i = 0; i < p->count; i++)
			offset += marshal_enum_pack_enum_orderd(&buffer[offset], p->names[i]);
	}else
	{
		offset = marshal_enum_pack_header(buffer, p->enum_name, p->count, TRUE, 0);
		for(i = 0; i < p->count; i++)
			offset += marshal_enum_pack_enum_orderd(&buffer[offset], p->names[i]);
	}
	marshal_enum_pack_final_size(buffer, offset);
	return offset;
}

MarshalTypeID marshal_enum_create(MarshalHandleHeader *h, char *name, uint8 count, char **names, int64 *values)
{
	MarshalEnumCreateParam param;
	MarshaParseParams parse_params;
	uint i, j;
	param.enum_name = name;
	param.names = names;
	param.values = values;
	param.count = count;
	param.size = MARSHAL_EML_NAME + MARSHAL_ENUM_MAX_NAME_SIZE;
	if(values != NULL)
		param.size += count << 3;
	for(i = 0; i < count; i++)
	{
		for(j = 0; names[j][i] != 0; i++);
		param.size += j + 1;
	}
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	if(values == NULL)
	{
		param.enum_id = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD;
		parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = marshal_enum_count_func;
		parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	}else
	{
		param.enum_id = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD;
		parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
		parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = marshal_enum_count_func;
	}
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_enum_create_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_enum_create_func;
	parse_params.write_func = marshal_enum_create_write_func;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	return param.enum_id;
}

uint marshal_enum_replace(MarshalHandleHeader *h, uint id, char *name, uint8 count, char **names, int64 *valuses);

#endif