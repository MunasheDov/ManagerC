
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

#define MARSHAL_ENUM_UNKNOWN_NAME "null"

MarshalType marshal_pack_enum_order_type(int64 *values, uint count)
{
	int64 min = 0, max = 0;
	uint i;
	for(i = 0; i < count; i++)
	{
		if(values[i] < min)
			min = values[i];
		if(values[i] > max)
			max = values[i];
	}		
	if(min < 0)
	{
		if(min >= -128 && max <= 127)
			return MARSHAL_TYPE_INT8;
		else if(min >= -32768 && max <= 32767)
			return MARSHAL_TYPE_INT16;
		else if(min >= -(int64)2147483648 && max <= 2147483647)
			return MARSHAL_TYPE_INT32;
		else
			return MARSHAL_TYPE_INT64;			
	}else
	{
		if(max < 256)
			return MARSHAL_TYPE_UINT8;
		else if(max < (int64)((uint64)1 << 16))
			return MARSHAL_TYPE_UINT16;
		else if(max < (int64)((uint64)1 << 32))
			return MARSHAL_TYPE_UINT32;
		else
			return MARSHAL_TYPE_INT64;			
	}
}

size_t marshal_pack_enum_pack(uint8 *data, MarshalTypeID type, char *name, uint member_count, MarshalTypeID value_type, void *values, char **names, boolean null_terminated)
{
	size_t size;
	uint i, j, mc;
	char *n;
	uint8 *d, *offset_write;
	uint16 offset;

	data[1] = (uint8)(type & 0xFF);
	data[2] = (uint8)((type >> 8) & 0xFF);
#ifdef MARSHAL_DEBUG
	if(member_count == 0)
	{
		printf("MARSHAL Error: An enum can not have zero members\n");
		return 0;
	}
	if(member_count > 256)
	{
		printf("MARSHAL Error: An enum can not have more than 256 members\n");
		return 0;
	}
#endif



	data[MARSHAL_ENUM_COUNT_OFFSET] = (uint8)(member_count - 1); 
	d = &data[6];
	if(values != NULL && value_type < MARSHAL_TYPE_END_OF_NUMBERS)
	{
		data[0] = MARSHAL_BT_ENUM_UNORDERD | (uint8)(value_type << 3);
		size = member_count << marshal_type_shift[value_type];
		memcpy(d, values, size);
		d += size;
	}else
		data[0] = MARSHAL_BT_ENUM_ORDERD;
	offset_write = d;
	
printf("post number %u", (uint)(d - data));

	d += ((member_count - 1) >> 2) & ~1;

printf("pre name %u",  (uint)(d - data));
	if(null_terminated)
	{
		n = name;
		for(j = 0; *n != '\0' && j < MARSHAL_LIMIT_NAME_SIZE_MAX; j++)
			*d++ = *n++;
		*d++ = 0;
		mc = member_count;
		printf("post name % u", (uint)(d - data));
		for(i = 0;;)
		{
			n = names[i];
			for(j = 0; *n != '\0' && j < MARSHAL_LIMIT_NAME_SIZE_MAX; j++)
				*d++ = *n++;
			*d++ = 0;
			if(++i == mc)
				break;
			if((i & 0x7) == 0)
			{
				offset = d - data;
				memcpy(offset_write, &offset, sizeof(uint16));
				offset_write += sizeof(uint16);			
			}
		}
		printf("post enums % u", (uint)(d - data));
	}else
	{
		n = name;
		for(j = 0; ((*n >= 'A' && *n >= 'Z') || (*n >= 'a' && *n >= 'z') || (*n >= '0' && *n >= '9') ||*n == '_') && j < MARSHAL_LIMIT_NAME_SIZE_MAX; j++)
			*d++ = *n++;
		*d++ = 0;
		mc = member_count;
		for(i = 0;;)
		{
			n = names[i];
			for(j = 0; ((*n >= 'A' && *n >= 'Z') || (*n >= 'a' && *n >= 'z') || (*n >= '0' && *n >= '9') ||*n == '_') && j < MARSHAL_LIMIT_NAME_SIZE_MAX; j++)
				*d++ = *n++;
			*d++ = 0;
			if(++i == mc)
				break;
			if((i & 0x7) == 0)
			{
				offset = d - data;
				memcpy(offset_write, &offset, sizeof(uint16));
				offset_write += sizeof(uint16);			
			}
		}	
	}
	size = d - data;
#ifdef MARSHAL_DEBUG
	if(size > 0xFFFF)
	{
		printf("MARSHAL Error: The sum of all enums excede 0xFFFF\n");
		return 0;
	}
#endif

printf("End %u", (uint)(d - data));

	data[3] = (uint8)(size & 0xFF); 
	data[4] = (uint8)((size >> 8) & 0xFF); 
	return size;
}

size_t marshal_pack_enum_pack_sizeof(char *name, uint member_count, MarshalTypeID value_type, char **names, boolean null_terminated)
{
	size_t size, pos, add;
	uint i;
	char *n;
	uint8 *d;
	size = 6;
#ifdef MARSHAL_DEBUG
	if(member_count == 0)
	{
		printf("MARSHAL Error: An enum can not have zero members\n");
		return 0;
	}
	if(member_count > 256)
	{
		printf("MARSHAL Error: An enum can not have more than 256 members\n");
		return 0;
	}
#endif


	if(value_type < MARSHAL_TYPE_END_OF_NUMBERS)
	{
		size += member_count << marshal_type_shift[value_type];
	}
	printf("Sizeof header %u", (uint)size);

	size += ((member_count - 1) >> 2) & ~1;
	printf("Sizeof list %u", (uint)size);

	if(null_terminated)
	{
		add = 0;
		for(n = name; *n != '\0'; n++)
			add++;
		if(add >= MARSHAL_LIMIT_NAME_SIZE_MAX)
			add = MARSHAL_LIMIT_NAME_SIZE_MAX - 1;
		size += add + 1;
		printf("Sizeof list %u", (uint)size);
		for(i = 0; i < member_count; i++)
		{
			add = 0;
			for(n = names[i]; *n != '\0'; n++)
				add++;
			if(add >= MARSHAL_LIMIT_NAME_SIZE_MAX)
				add = MARSHAL_LIMIT_NAME_SIZE_MAX - 1;
			size += add + 1;
		}

		printf("End %u", (uint)size);
	}else
	{
		add = 0;
		for(n = name; (*n >= 'A' && *n >= 'Z') || (*n >= 'a' && *n >= 'z') || (*n >= '0' && *n >= '9') ||*n == '_'; n++)
			add++;
		if(add >= MARSHAL_LIMIT_NAME_SIZE_MAX)
			add = MARSHAL_LIMIT_NAME_SIZE_MAX - 1;
		size += add + 1;
		for(i = 0; i < member_count; i++)
		{
			add = 0;
			for(n = names[i]; (*n >= 'A' && *n >= 'Z') || (*n >= 'a' && *n >= 'z') || (*n >= '0' && *n >= '9') ||*n == '_'; n++)
				add++;
			if(add >= MARSHAL_LIMIT_NAME_SIZE_MAX)
				add = MARSHAL_LIMIT_NAME_SIZE_MAX - 1;
			size += add + 1;
		}
	}
#ifdef MARSHAL_DEBUG
	if(size > 0xFFFF)
	{
		printf("MARSHAL Error: The sum of all enums excede 0xFFFF\n");
		return 0;
	}
#endif
	return size;
}



size_t marshal_pack_enum_unpack(uint8 *data, char **name, uint *member_count, MarshalTypeID *value_type, MarshalEnumValueBuffer *values, char *names[256])
{
	uint i, mc;
	uint8 *d;
	size_t skip;
	MarshalTypeID type;
	*member_count = mc = MARSHAL_PACK_ENUM_COUNT_GET(data) ;
	d = &data[6];
	if(data[0] != MARSHAL_BT_ENUM_ORDERD)
	{
		type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data);
		*value_type = type;
		skip = mc << marshal_type_shift[type];
		if(values != NULL)
			memcpy(values, d, skip);
		d += skip;
	}else
	{
		*value_type = MARSHAL_TYPE_BOUND_UINT8;
		if(values != NULL)
			for(i = 0; i < mc; i++)
				values->uint8_type[i] = i;
	}

	d += (((uint)data[5]) >> 2) & ~1;

	if(name != NULL)
		*name = (char *)d;
	while(*d != '\0')
		d++;
	d++;
	if(names != NULL)
	{
		for(i = 0; i < mc; i++)
		{
			names[i] = (char *)d;
			while(*d != '\0')
				d++;
			d++;
		}
		return d - data;
	}else
	{
		return MARSHAL_PACK_ENUM_SIZE_GET(data);
	}
}



char *marshal_pack_enum_unpack_name(uint8 *data)
{
	uint mc;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data) ;
	return &data[((data[5] + 1) << marshal_type_shift[MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 3]) + 6 + (((mc - 1) >> 2) & ~1)];
}

char *marshal_pack_enum_enum_get(uint8 *data, uint8 id)
{
	uint i, mc;
	uint8 *d;
	uint16 offset;
	mc = (uint)MARSHAL_PACK_ENUM_COUNT_GET(data);
	if((uint)id >= mc)
		return MARSHAL_ENUM_UNKNOWN_NAME;
	if(id < 7)
	{
		d = data + 6 + (data[0] != MARSHAL_BT_ENUM_ORDERD) * (mc << marshal_type_shift[data[0] >> 3]) + (((mc - 1) >> 2) & ~1);
		while(*d != '\0')
			d++;
		d++;
		mc = id;
	}else
	{
		d = data + 6 + (data[0] != MARSHAL_BT_ENUM_ORDERD) * (mc << marshal_type_shift[data[0] >> 3]);
		d = &d[(id >> 2) & ~1];
		memcpy(&offset, d, sizeof(uint16));
		d = data + offset;
		mc = id & 0x7;
	}
	for(i = 0; i < mc; i++)
	{
		while(*d != '\0')
			d++;
		d++;
	}
	return (char *)d;
}

uint marshal_pack_enum_enum_slot_lookup(uint8 *data, char *name)
{
	uint i, mc;
	uint8 *d, *n;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);
	d = data + 6 + (data[0] != MARSHAL_BT_ENUM_ORDERD) * (mc << marshal_type_shift[data[0] >> 3]) + (((mc - 1) >> 2) & ~1);
	while(*d != '\0')
		d++;
	d++;
	for(i = 0; i < mc; i++)
	{
		for(n = (uint8 *)name; *n == *d; n++)
		{
			if(*d == '\0')
				return i;
			d++;
		}
		while(*d != '\0')
			d++;
		d++;
	}
	return ~0;
}

uint marshal_pack_enum_enum_conversion(uint8 *output, uint8 *data_from, uint8 *data_to)
{
	uint i, j, mc_from, mc_to;
	uint8 *d_from, *d_to, *d, *n;
	mc_from = MARSHAL_PACK_ENUM_COUNT_GET(data_from);
	d_from = data_from + 6 + (data_from[0] != MARSHAL_BT_ENUM_ORDERD) * (mc_from << marshal_type_shift[data_from[0] >> 3]) + (((mc_from - 1) >> 2) & ~1);
	while(*d_from != '\0')
		d_from++;
	d_from++;
	mc_to = MARSHAL_PACK_ENUM_COUNT_GET(data_to);
	d_to = data_to + 6 + (data_to[0] != MARSHAL_BT_ENUM_ORDERD) * (mc_to << marshal_type_shift[data_to[0] >> 3]) + (((mc_to - 1) >> 2) & ~1);
	while(*d_to != '\0')
		d_to++;
	d_to++;
	for(i = 0; i < mc_from; i++)
	{
		d = d_to;
		output[i] = 0;
		for(j = 0; j < mc_to; j++)
		{
			for(n = (uint8 *)d_from; *n == *d; n++)
			{
				if(*d == '\0')
				{
					output[i] = j;
					goto next;
				}
				d++;
			}
			while(*d != '\0')
				d++;
			d++;
		}
		next :
		while(*d_from != '\0')
			d_from++;
		d_from++;
	}
	return mc_from;
}


int64 marshal_pack_enum_enum_value_lookup(uint8 *data, char *name)
{
	uint i, mc;
	uint8 *d, *n;
	uint8 uint8_type;
	int8 int8_type;
	int16 int16_type;
	uint16 uint16_type;
	int32 int32_type;
	uint32 uint32_type;
	int64 int64_type;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);
	d = &data[(mc << marshal_type_shift[data[0] >> 3]) + 6 + (((mc - 1) >> 2) & ~1)];
	while(*d != '\0')
		d++;
	d++;
	for(i = 0; i < mc; i++)
	{
		for(n = (uint8 *)name; *n == *d; n++)
		{
			if(*d == '\0')
			{
				switch(MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data))
				{
					case MARSHAL_TYPE_INT8 :
						memcpy(&int8_type, &data[i * sizeof(int8) + 5], sizeof(int8));
						return (int64)int8_type;
					break;
					case MARSHAL_TYPE_INT16 :
						memcpy(&int16_type, &data[i * sizeof(int16) + 5], sizeof(int16));
						return (int64)int16_type;
					break;
					case MARSHAL_TYPE_INT32 :
						memcpy(&int32_type, &data[i * sizeof(int32) + 5], sizeof(int32));
						return (int64)int32_type;
					break;
					case MARSHAL_TYPE_INT64 :
						memcpy(&int64_type, &data[i * sizeof(int64) + 5], sizeof(int64));
						return int64_type;
					break;
					case MARSHAL_TYPE_UINT8 :
						memcpy(&uint8_type, &data[i * sizeof(uint8) + 5], sizeof(uint8));
						return (int64)uint8_type;
					break;
					case MARSHAL_TYPE_UINT16 :
						memcpy(&uint16_type, &data[i * sizeof(uint16) + 5], sizeof(uint16));
						return (int64)uint16_type;
					break;
					case MARSHAL_TYPE_UINT32 :
						memcpy(&uint32_type, &data[i * sizeof(uint32) + 5], sizeof(uint32));
						return (int64)uint32_type;
					break;
				}
			}
			d++;
		}
		while(*d != '\0')
			d++;
		d++;
	}
	return 0;
}

/*
uint marshal_pack_enum_enum_slot_lookup(uint8 *data, char *name)
{
	uint i, mc;
	uint8 *d, *n;
	mc = data[4];
	mc++;
	d = &data[(mc << marshal_type_shift[data[0] >> 3]) + 5];
	while(*d != '\0')
		d++;
	d++;
	for(i = 0; i < mc; i++)
	{
		for(n = (uint8 *)name; *n == *d; n++)
		{
			if(*d == '\0')
				return i;
			d++;
		}
		while(*d != '\0')
			d++;
		d++;
	}
	return ~0;
}
*/

uint8 *marshal_pack_enum_id_value_lookup(uint8 *data, uint8 id)
{
	if(id < MARSHAL_PACK_ENUM_COUNT_GET(data))
		return &data[(id << marshal_type_shift[data[0] >> 3]) + 6];
	return NULL;
}


void marshal_pack_enum_id_value_array_lookup(uint8 *data, uint8 *ids, uint array_length, uint8 *write_buffer, MarshalTypeID write_type)
{
	MarshalTypeID enum_type;
	uint i, mc;
	size_t read_size, write_size;
	uint8 types;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);
	enum_type = data[0] >> 3;
	types = (enum_type << 4) | write_type;
	read_size = marshal_type_size[enum_type];
	write_size = marshal_type_size[write_type];
	data += 6;
	for(i = 0; i < array_length; i++)
	{
		if(ids[i] < mc)
			marshal_generated_conversion_read(&data[ids[i] * read_size], write_buffer, types, 1);
		else
			memset(write_buffer, 0, write_size);
		write_buffer += write_size;
	}
}

void marshal_pack_enum_value_array_lookup(uint8 *data, uint8 *ids, MarshalTypeID id_type, uint array_length, uint8 *write_buffer, MarshalTypeID write_type)
{
	MarshalTypeID enum_type;
	MarshalConvertParam param;
	void (*convert_from_enum_func)(void* read, void* write, MarshalConvertParam * param);
	void (*convert_to_value_func)(void* read, void* write, MarshalConvertParam * param);
	uint64 unsiged_array[256], unsigned_value;
	uint64 siged_array[256], signed_value, zero = 0;
	size_t type_size;
	uint i, j, mc;
	uint8 *d;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);
	d = &data[(mc << marshal_type_shift[data[0] >> 3]) + 6];
	while(*d != '\0')
		d++;
	d++;
	enum_type = data[0] >> 3;
	type_size = marshal_type_size[write_type];
	if(enum_type <= MARSHAL_TYPE_INT64) /* signed values */ 
	{
		param.size = mc;
		convert_from_enum_func = marshal_generated_lookup_table_vector[(enum_type << 4) | MARSHAL_TYPE_INT64];
		convert_from_enum_func(&data[5], siged_array, &param);


		if(id_type <= MARSHAL_TYPE_INT64)
		{
			convert_from_enum_func = marshal_generated_lookup_table[(id_type << 4) | MARSHAL_TYPE_INT64];
			convert_to_value_func = marshal_generated_lookup_table[(MARSHAL_TYPE_INT64 << 4) | write_type];
			for(i = 0; i < array_length; i++)
			{
				convert_from_enum_func(ids, &signed_value, NULL);
				for(j = 0; TRUE; j++)
				{
					if(j == mc)
					{
						convert_to_value_func(&zero, write_buffer, NULL);
						write_buffer += type_size;
						break;
					}
					if(siged_array[i] == signed_value)
					{
						convert_to_value_func(&signed_value, write_buffer, NULL);
						write_buffer += type_size;
						break;
					}
				}
			}
		}else
		{
			convert_from_enum_func = marshal_generated_lookup_table[(id_type << 4) | MARSHAL_TYPE_UINT64];
			convert_to_value_func = marshal_generated_lookup_table[(MARSHAL_TYPE_UINT64 << 4) | write_type];
			for(i = 0; i < array_length; i++)
			{
				convert_from_enum_func(ids, &unsigned_value, NULL);
				for(j = 0; TRUE; j++)
				{
					if(j == mc)
					{
						convert_to_value_func(&zero, write_buffer, NULL);
						write_buffer += type_size;
						break;
					}
					if(siged_array[i] == unsigned_value && siged_array[i] >= 0)
					{
						convert_to_value_func(&unsigned_value, write_buffer, NULL);
						write_buffer += type_size;
						break;
					}
				}
			}
		}

	}else
	{
		param.size = mc;
		convert_from_enum_func = marshal_generated_lookup_table_vector[(enum_type << 4) | MARSHAL_TYPE_UINT64];
		convert_from_enum_func(&data[5], unsiged_array, &param);

		if(id_type <= MARSHAL_TYPE_INT64)
		{
			convert_from_enum_func = marshal_generated_lookup_table[(id_type << 4) | MARSHAL_TYPE_INT64];
			for(i = 0; i < array_length; i++)
			{
				convert_from_enum_func(ids, &signed_value, NULL);
				for(j = 0; TRUE; j++)
				{
					if(j == mc)
					{
						write_buffer[i] = 0;
						break;
					}
					if(unsiged_array[i] == signed_value && signed_value >= 0)
					{
						write_buffer[i] = j;
						break;
					}
				}
			}
		}else
		{
			convert_from_enum_func = marshal_generated_lookup_table[(id_type << 4) | MARSHAL_TYPE_UINT64];
			for(i = 0; i < array_length; i++)
			{
				convert_from_enum_func(ids, &unsigned_value, NULL);
				for(j = 0; TRUE; j++)
				{
					if(j == mc)
					{
						write_buffer[i] = 0;
						break;
					}
					if(unsiged_array[i] == unsigned_value)
					{
						write_buffer[i] = j;
						break;
					}
				}
			}
		}
	}
}


char *marshal_pack_enum_value_name_get(uint8 *data, int64 value)
{
	uint i, mc;
	uint8 *d;
	uint8 uint8_type, uint8_test;
	int8 int8_type, int8_test;
	int16 int16_type, int16_test;
	uint16 uint16_type, uint16_test;
	int32 int32_type, int32_test;
	uint32 uint32_type, uint32_test;
	int64 int64_type;
	d = &data[6];
	while(*d != '\0')
		d++;
	d++;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);


	switch(MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 3)
	{
		case MARSHAL_TYPE_INT8 :
			if(value > (int64)127 || value < -(int64)128)
				return MARSHAL_ENUM_UNKNOWN_NAME;
			int8_test = (int8)value;
			for(i = 0; i < mc; i++)
			{
				memcpy(&int8_type, d, sizeof(int8));
				if(int8_type == int8_test)
					break;
				d += sizeof(int8);
			}
		break;
		case MARSHAL_TYPE_INT16 :
			if(value > (int64)32767 || value < -(int64)32768)
				return MARSHAL_ENUM_UNKNOWN_NAME;
			int16_test = (int16)value;
			for(i = 0; i < mc; i++)
			{
				memcpy(&int16_type, d, sizeof(int16));
				if(int16_type == int16_test)
					break;
				d += sizeof(int16);
			}
		break;
		case MARSHAL_TYPE_INT32 :
			if(value > (int64)2147483647 || value < -(int64)2147483648)
				return MARSHAL_ENUM_UNKNOWN_NAME;
			int32_test = (int32)value;
			for(i = 0; i < mc; i++)
			{
				memcpy(&int32_type, d, sizeof(int32));
				if(int32_type == int32_test)
					break;
				d += sizeof(int32);
			}
		break;
		case MARSHAL_TYPE_INT64 :
			for(i = 0; i < mc; i++)
			{
				memcpy(&int64_type, d, sizeof(int64));
				if(int64_type == value)
					break;
				d += sizeof(int64);
			}
		break;
		case MARSHAL_TYPE_UINT8 :
			if(value > (int64)255 || value < 0)
				return MARSHAL_ENUM_UNKNOWN_NAME;
			uint8_test = (int8)value;
			for(i = 0; i < mc; i++)
			{
				memcpy(&uint8_type, d, sizeof(uint8));
				if(uint8_type == uint8_test)
					break;
				d += sizeof(uint8);
			}
		break;
		case MARSHAL_TYPE_UINT16 :
			if(value >= ((int64)1 << 16) || value < 0)
				return MARSHAL_ENUM_UNKNOWN_NAME;
			uint16_test = (int16)value;
			for(i = 0; i < mc; i++)
			{
				memcpy(&uint16_type, d, sizeof(uint16));
				if(uint16_type == uint16_test)
					break;
				d += sizeof(uint16);
			}
		break;
		case MARSHAL_TYPE_UINT32 :
			if(value >= ((int64)1 << 32) || value < 0)
				return MARSHAL_ENUM_UNKNOWN_NAME;
			uint32_test = (uint32)value;
			for(i = 0; i < mc; i++)
			{
				memcpy(&uint32_type, d, sizeof(uint32));
				if(uint32_type == uint32_test)
					break;
				d += sizeof(uint32);
			}
		break;
	}
	if(i == mc)
		return MARSHAL_ENUM_UNKNOWN_NAME;
	d = &data[(mc << marshal_type_shift[MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 3]) + 5];
	mc = i;
	for(i = 0; i < mc; i++)
	{
		while(*d != '\0')
			d++;
		d++;
	}
	return d;
}


uint marshal_pack_enum_value_slot_get(uint8 *data, uint8 *value)
{
	uint i, mc;
	uint8 *d, *end;
	MarshalTypeID type;
	size_t size;
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);
	if((data[0] & 7) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
	{
		if((uint)*value < mc)
			return (uint)*value;
		return ~0;
	}
	d = &data[6];
	size = marshal_type_size[MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 15];
	switch(size)
	{
		case 1 :
			for(end = d + mc; d != end; d++)
				if(*value == *d)
					return d - &data[5];
		break;
		case 2 :
			for(end = d + mc; d != end; d += 2)
				if(memcmp(d, value, 2))
					return (d - &data[5]) >> 1;
		break;
		case 4 :
			for(end = d + mc; d != end; d += 4)
				if(memcmp(d, value, 4))
					return (d - &data[5]) >> 2;
		break;
		case 8 :
			for(end = d + mc; d != end; d += 8)
				if(memcmp(d, value, 8))
					return (d - &data[5]) >> 3;
		break;
	}
	return ~0;
}

uint marshal_pack_enum_value_typed_to_slot_get(uint8 *data, void *value, MarshalTypeID type)
{
	uint8 value_buffer[8];
	marshal_generated_lookup_table[(type << 4) | (MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 15)](value, value_buffer, NULL);
	return marshal_pack_enum_value_slot_get(data, value_buffer);	
}

void marshal_pack_enum_slot_to_value_typed_get(uint8 *data, uint slot, void *output, MarshalTypeID type)
{
	MarshalTypeID enum_type;
	enum_type = (MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 15);
	marshal_generated_lookup_table[(enum_type << 4) | type](&data[5 + (slot << marshal_type_shift[enum_type])], output, NULL); 	
}


size_t marshal_pack_enum_validate(uint8 *data, size_t size, boolean silent)
{
	size_t expected_size;
	MarshalTypeID type;
	uint i, j, mc;
	uint8 *d, *end;
	if(size < 6)
	{
		if(!silent)
			printf("MARSHAL Error: Not enough memory to store header of enum.\n");
		return 0;
	}

	type = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
	if(!MARSHAL_TYPE_IS_ENUM(type))
	{
		if(!silent)
			printf("MARSHAL Error: Type stored as enum is does not have an enum id.\n");
		return 0;
	}
	if((data[0] != MARSHAL_BT_ENUM_ORDERD) != ((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD))
	{
		if(!silent)
			printf("MARSHAL Error: Enum Ordering is does not match header ordering.\n");
		return 0;
	}

	expected_size = MARSHAL_PACK_ENUM_SIZE_GET(data);
	if(size < expected_size)
	{
		if(!silent)
			printf("MARSHAL Error: Not enough memory to store reported sizeof enum.\n");
		return 0;
	}
	mc = MARSHAL_PACK_ENUM_COUNT_GET(data);
	i = 6;
	if(data[0] != MARSHAL_BT_ENUM_ORDERD)
		i += (mc << marshal_type_shift[MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(data) & 3]);
	if(i > size)
	{
		if(!silent)
			printf("MARSHAL Error: Not enough memory to store reported values.\n");
		return 0;
	}
	d = &data[i];

	d += (((uint)data[5]) >> 2) & ~1;

	end = data + expected_size;


	for(j = MARSHAL_LIMIT_NAME_SIZE_MAX - 1; *d != '\0'; j--)
	{
		if(j == 0)
		{
			if(!silent)
				printf("MARSHAL Error: Enum name is longar than MARSHAL_LIMIT_NAME_SIZE_MAX.\n");
			return 0;
		}
		if(d == end)
		{
			if(!silent)
				printf("MARSHAL Error: Not enough memory to store reported sizeof enum.\n");
			return 0;
		}
		d++;
	}
	d++;
	if(d >= end)
	{
		if(!silent)
			printf("MARSHAL Error: Not enough memory to store reported sizeof enum.\n");
		return 0;
	}

	for(i = 0; i < mc; i++)
	{
		for(j = MARSHAL_LIMIT_NAME_SIZE_MAX - 1; *d != '\0'; j--)
		{
			if(j == 0)
			{
				if(!silent)
					printf("MARSHAL Error: Enum member name is longar than MARSHAL_LIMIT_NAME_SIZE_MAX.\n");
				return 0;
			}
			if(d == end)
			{
				if(!silent)
					printf("MARSHAL Error: Not enough memory to store reported sizeof enum.\n");
				return 0;
			}
			d++;
		}
		if(d == end)
		{
			if(!silent)
				printf("MARSHAL Error: Not enough memory to store reported sizeof enum.\n");
			return 0;
		}
		d++;
	}
	if(d == end)
		return d - data;
	if(!silent)
		printf("MARSHAL Error: Memmory left after enumeratuion of enum names.\n");
	return 0;
}
