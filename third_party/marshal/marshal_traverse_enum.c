
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"


#ifdef DEPRICATED

typedef struct{
	MarshalEnum *output;
	uint counter;
	uint target;
}MarshalEnumParam;


typedef struct{
	uint8 *output;
	uint counter;
	uint target;
}MarshalEnumFindParam;

MarshalParseFuncCommand marshal_traverse_enum_find_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	if(((MarshalEnumFindParam *)user)->counter == ((MarshalEnumParam *)user)->target)
	{
		((MarshalEnumFindParam *)user)->output = buffer;
		return MARSHAL_PFC_DONE;
	}
	((MarshalEnumFindParam *)user)->counter += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}
/*
uint8 *marshal_enum_find(MarshalHandleHeader *h, MarshalEnum *output, uint id)
{ 
	MarshalEnumFindParam param;
	MarshaParseParams parse_params;
	uint8 *buffer, enum_value;
	uint i;
	param.counter = 0;
	param.target = id;
	param.output = output;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	if((id & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
	{
		parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = marshal_traverse_enum_extract_func;
		parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	}else
	{
		parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
		parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = marshal_traverse_enum_extract_func;
	}
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	return param.counter == 0xFFFFFFFF;
}


MarshalParseFuncCommand marshal_traverse_enum_extract_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	MarshalEnum *enum_declaration;
	uint i, count, type;
	uint8 uint8_type;
	int8 int8_type;
	int16 int16_type;
	uint16 uint16_type;
	int32 int32_type;
	uint32 uint32_type;
	int64 int64_type;
	if(((MarshalEnumParam *)user)->counter++ == ((MarshalEnumParam *)user)->target)
	{
		((MarshalEnumParam *)user)->counter = 0xFFFFFFFF;
		count = buffer[MARSHAL_EML_COUNT];
		enum_declaration = ((MarshalEnumParam *)user)->output;
		enum_declaration->member_count = buffer[MARSHAL_EML_COUNT];
		type = buffer[MARSHAL_EML_ORDERD];
		enum_declaration->name = buffer = &buffer[MARSHAL_EML_NAME];
		while(*buffer != 0)
			buffer++;
		buffer++;
		if((type & 7) == MARSHAL_BTO_ENUM_ORDERD)
		{
			for(i = 0;;)
			{
				enum_declaration->values[i]= i;
				enum_declaration->names[i] = buffer;
				if(++i < count)
					return MARSHAL_PFC_DONE;
				while(*buffer != 0)
					buffer++;
				buffer++;
			}
		}else
		{
			type >>= 4;
			switch(type)
			{
				case MARSHAL_TYPE_INT8 :
					for(i = 0; i < count; i++)
					{
						memcpy(&int8_type, buffer, sizeof(int8));
						enum_declaration->values[i] = (int64)int8_type;
						buffer += sizeof(int8);
					}
				break;
				case MARSHAL_TYPE_INT16 :
					for(i = 0; i < count; i++)
					{
						memcpy(&int16_type, buffer, sizeof(int16));
						enum_declaration->values[i] = (int64)int16_type;
						buffer += sizeof(int16);
					}
				break;
				case MARSHAL_TYPE_INT32 :
					for(i = 0; i < count; i++)
					{
						memcpy(&int32_type, buffer, sizeof(int32));
						enum_declaration->values[i] = (int64)int8_type;
						buffer += sizeof(int32);
					}
				break;
				case MARSHAL_TYPE_INT64 :
					for(i = 0; i < count; i++)
					{
						memcpy(&enum_declaration->values[i], buffer, sizeof(int64));
						buffer += sizeof(int64);
					}
				break;
				case MARSHAL_TYPE_UINT8 :
					for(i = 0; i < count; i++)
					{
						memcpy(&uint8_type, buffer, sizeof(uint8));
						enum_declaration->values[i] = (uint64)uint8_type;
						buffer += sizeof(uint8);
					}
				break;
				case MARSHAL_TYPE_UINT16 :
					for(i = 0; i < count; i++)
					{
						memcpy(&uint16_type, buffer, sizeof(uint16));
						enum_declaration->values[i] = (uint64)uint16_type;
						buffer += sizeof(uint16);
					}
				break;
				case MARSHAL_TYPE_UINT32 :
					for(i = 0; i < count; i++)
					{
						memcpy(&uint32_type, buffer, sizeof(uint32));
						enum_declaration->values[i] = (uint64)uint32_type;
						buffer += sizeof(uint32);
					}
				break;
			}
			for(i = 0;;)
			{
				enum_declaration->names[i] = buffer;
				if(++i == count)
					return MARSHAL_PFC_DONE;
				while(*buffer != 0)
					buffer++;
				buffer++;
			}
		}
	}
	return MARSHAL_PFC_KEEP_GOING;
}

boolean marshal_traverse_enum_get(MarshalHandleHeader *h, MarshalEnum *output, uint id)
{ 
	MarshalEnumParam param;
	MarshaParseParams parse_params;
	uint8 *buffer, enum_value;
	uint i;
	param.counter = 0;
	param.target = id;
	param.output = output;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = marshal_traverse_enum_extract_func;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = marshal_traverse_enum_extract_func;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	return param.counter == 0xFFFFFFFF;
}

int64 marshal_enum_enum_to_int64(MarshalHandleHeader *h, MarshalTypeID enum_type, uint8 unim_value);

uint8 marshal_enum_int64_to_enum(MarshalHandleHeader *h, MarshalTypeID enum_type, int64 value);
boolean marshal_enum_enum_to_text(MarshalHandleHeader *h, MarshalTypeID enum_type, uint8 enum_value, char text_buffer, size_t buffer_size);
*/

#endif