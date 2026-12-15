
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"



/*
	Struct memory layout:
	byte[0] = Struct type.
	data[1] = (type_id - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;

	byte[2] = struct size
	byte[3] = struct size >> 8
	byte[4] = struct size >> 16
	byte[5] = header size - MARSHAL_STRUCT_MIN_SIZE
	byte[6] = name start;



#define MARSHAL_PACK_STRUCT_SIZE_GET(d) ((size_t)(d)[2] | (((size_t)(d)[3]) << 8) | (((size_t)(d)[4]) << 16))
#define MARSHAL_PACK_STRUCT_TYPE_ID_GET(d) (MARSHAL_TYPE_CUSTOM_ID_START + ((MarshalTypeID)(d)[1] << 2))
#define MARSHAL_STRUCT_HEADER_SIZE(d) ((d)[5] + MARSHAL_STRUCT_MIN_SIZE)
#define MARSHAL_STRUCT_NAME_OFFSET 6

*/

size_t marshal_struct_pack_sizeof(char *name, char *comment)
{
	size_t size, i;
	size = MARSHAL_STRUCT_NAME_OFFSET + 1;
	for(i = 0; name[i] != 0; i++);
	size += i;
	if(comment != NULL && comment[0] != '\0')
	{			
		for(i = 0; comment[i] != 0; i++);
		size += i + 1;
	}
	if(size > 255 + MARSHAL_STRUCT_MIN_SIZE)
		return 255 + MARSHAL_STRUCT_MIN_SIZE;
	else
		return size;
}

size_t marshal_struct_unpack(uint8 *data, MarshalTypeID *type_id, char **name, char **comment)
{
	size_t size, i;
	*type_id = (MarshalTypeID)data[1] | ((MarshalTypeID)data[2] << 8);
	*name = &data[MARSHAL_STRUCT_NAME_OFFSET];
	for(size = MARSHAL_STRUCT_NAME_OFFSET; data[size] != 0; size++);
	size++;
	if(data[0] & (1 << 4))				
		*comment = &data[size];
	return MARSHAL_STRUCT_HEADER_SIZE(data);
}

size_t marshal_struct_unpack_sizeof(uint8 *data)
{
	size_t progress, size_of = 0;
	size_t size, data_size, member_size;
	uint8 *end;
	end = data + MARSHAL_PACK_STRUCT_SIZE_GET(data);
	data += MARSHAL_STRUCT_HEADER_SIZE(data);
	while(data != end)
	{
		member_size = MARSHAL_STRUCT_MEMBER_SIZE(data);
		data_size = MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
		data += member_size;
		size_of += data_size;
	}
	return size_of;
}




uint marshal_struct_member_count(MarshalHandleHeader *h, MarshalTypeID struct_type_id)
{
	size_t progress, size_of = 0;
	size_t size;
	uint count;
	uint32 data_size;
	uint8 *data, *end;
	if((data = marshal_handle_parse_struct_find(h, struct_type_id)) == NULL)
		return FALSE;
	end = data + MARSHAL_PACK_STRUCT_SIZE_GET(data);
	data += MARSHAL_STRUCT_HEADER_SIZE(data);
	for(count = 0; data != end; count++)
		data += MARSHAL_STRUCT_MEMBER_SIZE(data);
	return count;
}



boolean marshal_struct_unpack_default_value(uint8 *data, uint8 *memory_buffer, size_t *size_of_out)
{
	boolean output = FALSE;
	size_t progress, size_of = 0;
	size_t size, data_size, member_size;
	uint8 *end;
	end = data + MARSHAL_PACK_STRUCT_SIZE_GET(data);
	data += MARSHAL_STRUCT_HEADER_SIZE(data);
	while(data != end)
	{
		data_size = MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
		member_size = MARSHAL_STRUCT_MEMBER_SIZE(data);
		if(data[MARSHAL_MPLO_HEADER] & (1 << MARSHAL_MPLO_DEFAULT))
		{
			memcpy(memory_buffer, &data[member_size - data_size], data_size);
			data += data_size;
			output = TRUE;
		}else
			memset(memory_buffer, 0, data_size);
		data += member_size;
		memory_buffer += data_size;
		size_of += data_size;
	}
	*size_of_out = size_of;
	return output;
}



size_t marshal_struct_pack(uint8 *data, MarshalTypeID type_id, char *name, char *comment, uint8 unit)
{
	size_t i, max;
	char *d;
	data[0] = MARSHAL_BT_STRUCT;
	data[1] = (uint8)(type_id & 0xFF);
	data[2] = (uint8)((type_id >> 8) & 0xFF);
	data[3] = unit;
	d = (char *)&data[MARSHAL_STRUCT_NAME_OFFSET];
	for(i = 0; name[i] != 0 && i < MARSHAL_LIMIT_NAME_SIZE_MAX; i++)
		*d++ = name[i];
	*d++ = 0;
	if(comment != NULL && comment[0] != '\0')
	{
		data[0] |= 1 << 4;
		max = MARSHAL_STRUCT_MIN_SIZE + 256 - (d - (char *)data) - 1;
		for(i = 0; i < max && comment[i] != 0; i++)
			*d++ = comment[i];
		*d++ = 0;
	}
	i = d - (char *)data;
	data[7] = (uint8)(i - MARSHAL_STRUCT_MIN_SIZE);
	return i;
}

void marshal_struct_pack_size(uint8 *data, size_t size)
{
	data[4] = (size & 0xFF);
	data[5] = ((size >> 8) & 0xFF);
	data[6] = ((size >> 16) & 0xFF);
}

size_t marshal_struct_validate(uint8 *data, size_t size, boolean silent)
{
	size_t struct_size, i, add, expected_header_size;
	struct_size = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	if(struct_size > size)
	{
		if(!silent)
			printf("MARSHAL Error: The struct uses more memory than available.\n");
		return 0;
	}
	expected_header_size = (size_t)data[7] + MARSHAL_STRUCT_MIN_SIZE;
	for(i = MARSHAL_STRUCT_NAME_OFFSET; ; i++)
	{
		if(i == size)
		{
			if(!silent)
				printf("MARSHAL Error: The struct has a non terminated name.\n");
			return 0;
		}
		if(data[i] == 0)
			break;
	}
	i++;
	if(data[0] & (1 << 4))
	{				
		for(;; i++)
		{
			if(i == size)
			{
				if(!silent)
					printf("MARSHAL Error: The struct has a non terminated comment.\n");
				return 0;
			}
			if(data[i] == 0)
				break;
		}
		i++;
	}
	if(i != expected_header_size)
	{
		if(!silent)
			printf("MARSHAL Error: The struct has a non expected header size.\n");
		return 0;
	}
	for(; i < struct_size; i += add)
		if((add = marshal_member_validate(&data[i], struct_size - i, FALSE)) == 0)
			return 0;
	return struct_size;
}



size_t marshal_member_pack(uint8 *data, MarshalTypeID type, uint32 vector, char *name, uint32 unit, MarshalStructMemberRange *range, void *default_value, char *comment)
{
	size_t size, type_size, array_size;
	uint32 vector_minus_one;
	uint8 *d, *end;
	uint i;
	char *n;

#ifdef MARSHAL_DEBUG
	if(MARSHAL_TYPE_IS_POINTER(type))
	{
		if(default_value)
		{
			printf("MARSHAL Error: pointer members can not have default values\n");
			exit(0);
		}
		if(vector != 1)
		{
			printf("MARSHAL Error: pointer members must have vector value 1\n");
			exit(0);
		}
	}
	if(!MARSHAL_TYPE_CAN_BE_VECTOR(type) && vector != 1)
	{
		printf("MARSHAL Error: type %u members must have vector value 1\n");
		exit(0);
	}
	if(vector != 1 && MARSHAL_TYPE_IS_ENUM(type))
	{
		printf("MARSHAL Error: enum members must have vector value 1\n");
		exit(0);
	}
#endif

	data[0] = 0;

	
	if(type < MARSHAL_TYPE_CUSTOM_ID_START)
		data[2] = (uint8)((vector << marshal_type_shift[type]) - 1);
	else if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) <= MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION)
		data[2] = sizeof(MarshalAllocationID) - 1;
	else
		data[2] = sizeof(uint8) - 1;
	d = &data[3];
	if(type > 255)
	{
		d[0] = (uint8)(type & 0xFF);
		d[1] = (uint8)((type >> 8) & 0xFF);
		d += 2;
		data[0] |= 1 << MARSHAL_MPEB_TYPE_EXPANDED;
	}else
		*d++ = (uint8)type;
	for(i = 0; name[i] != '\0' && i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1; i++)
		*d++ = name[i];
	while(i++ < 3)
		*d++ = '\0';
	*d++ = '\0';
	if(unit != 0)
	{
		if(unit < 1 << 8)
		{
			*d++ = (uint8)unit;
			data[0] |= 1 << MARSHAL_MPEB_UNIT_SIZE;
		}else if(unit < 1 << 16)
		{
			d[0] = (uint8)(unit & 0xFF);
			d[1] = (uint8)((unit >> 8) & 0xFF);
			d += sizeof(uint32);
			data[0] |= 2 << MARSHAL_MPEB_UNIT_SIZE;
		}else
		{
			d[0] = (uint8)(unit & 0xFF);
			d[1] = (uint8)((unit >> 8) & 0xFF);
			d[2] = (uint8)((unit >> 16) & 0xFF);
			d[3] = (uint8)((unit >> 24) & 0xFF);
			d += sizeof(uint32);
			data[0] |= 3 << MARSHAL_MPEB_UNIT_SIZE;
		}
	}

	if(type < MARSHAL_TYPE_CUSTOM_ID_START)
		type_size = marshal_type_shift[type];
	else
		type_size = 0;
	if(default_value)
	{
		array_size = vector;
		if(type < MARSHAL_TYPE_CUSTOM_ID_START)
			array_size = vector << type_size;
		data[0] |= 1 << MARSHAL_MPEB_DEFAULT_ENABLE;
	}else
		array_size = 0;

	if(comment != NULL)
	{
		data[0] |= 1 << MARSHAL_MPEB_COMMENT_ENABLE;
		end = d + 1024 - MARSHAL_STRUCT_MEMBER_MIN_SIZE - array_size - sizeof(double) * 2;
		while(d < end && *comment != '\0')
			*d++ = *comment++;
		*d++ = '\0';
	}
	if(range != NULL)
	{
		data[0] |= 1 << MARSHAL_MPEB_RANGE_ENABLE;
		if(type >= MARSHAL_TYPE_BOUND_UINT8 && type <= MARSHAL_TYPE_BOUND_UINT64)
		{
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_write((uint8 *)range, d, (uint8)((MARSHAL_TYPE_REAL64 << 4) | MARSHAL_TYPE_REAL64), 2);
#else
			memcpy(d, range, sizeof(double) * 2);
#endif
			d += sizeof(double) * 2;
		}else
		{
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_write((uint8 *)range, d, (uint8)((type << 4) | type), 2);
#else
			memcpy(d, range, marshal_type_size[type] << 1);
#endif
			d += marshal_type_size[type] << 1;
		}
	}
	
	if(default_value)
	{
#ifndef MARSHAL_LITTLE_ENDIAN
		marshal_generated_conversion_write((uint8 *)range, d, (uint8)((type << 4) | type), vector);
#else
		memcpy(d, default_value, vector << type_size);
#endif
		d += array_size;
	}
	size = d - data;
	data[MARSHAL_MPLO_MEMBER_SIZE] = (uint8)(size & 0xFF);
	data[MARSHAL_MPLO_HEADER] |= (uint8)((size >> (8 - MARSHAL_MPEB_EXTENDED_MEMBER_SIZE)) & (3 << MARSHAL_MPEB_EXTENDED_MEMBER_SIZE));		
	return size;
}

size_t marshal_member_pack_new(uint8 *data, MarshalStructMember *member)
{
	size_t size, type_size, array_size;
	uint32 vector_minus_one;
	uint8 *d, *end;
	uint i;
	char *n;

#ifdef MARSHAL_DEBUG
	if(MARSHAL_TYPE_IS_POINTER(member->type))
	{
		if(member->has_default)
		{
			printf("MARSHAL Error: pointer members can not have default values\n");
			exit(0);
		}
		if(member->vector != 1)
		{
			printf("MARSHAL Error: pointer members must have vector value 1\n");
			exit(0);
		}
	}
	if(!MARSHAL_TYPE_CAN_BE_VECTOR(member->type) && member->vector != 1)
	{
		printf("MARSHAL Error: type %u members must have vector value 1\n");
		exit(0);
	}
	if(member->vector != 1 && MARSHAL_TYPE_IS_ENUM(member->type))
	{
		printf("MARSHAL Error: enum members must have vector value 1\n");
		exit(0);
	}
#endif

	data[0] = 0;

	d = &data[2];
	if(member->type < MARSHAL_TYPE_CUSTOM_ID_START)
		*d++ = (uint8)((member->vector << marshal_type_shift[member->type]) - 1);
	else if((member->type & MARSHAL_TYPE_CUSTOM_ID_MASK) <= MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION)
		*d++ = sizeof(MarshalAllocationID) - 1;
	else
		*d++ = sizeof(uint8) - 1;
	if(member->type > 255)
	{
		d[0] = (uint8)(member->type & 0xFF);
		d[1] = (uint8)((member->type >> 8) & 0xFF);
		d += 2;
		data[0] |= 1 << MARSHAL_MPEB_TYPE_EXPANDED;
	} else
		*d++ = (uint8)member->type;
	for(i = 0; member->name[i] != '\0' && i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1; i++)
		*d++ = member->name[i];
	while(i++ < 3)
		*d++ = '\0';
	*d++ = '\0';
	if(member->unit != 0)
	{
		if(member->unit < 1 << 8)
		{
			*d++ = (uint8)member->unit;
			data[0] |= 1 << MARSHAL_MPEB_UNIT_SIZE;
		} else if(member->unit < 1 << 16)
		{
			d[0] = (uint8)(member->unit & 0xFF);
			d[1] = (uint8)((member->unit >> 8) & 0xFF);
			d += sizeof(uint16);
			data[0] |= 2 << MARSHAL_MPEB_UNIT_SIZE;
		} else
		{
			d[0] = (uint8)(member->unit & 0xFF);
			d[1] = (uint8)((member->unit >> 8) & 0xFF);
			d[2] = (uint8)((member->unit >> 16) & 0xFF);
			d[3] = (uint8)((member->unit >> 24) & 0xFF);
			d += sizeof(uint32);
			data[0] |= 3 << MARSHAL_MPEB_UNIT_SIZE;
		}
	}

	if(member->type < MARSHAL_TYPE_CUSTOM_ID_START)
		type_size = marshal_type_shift[member->type];
	else
		type_size = 0;
	if(member->has_default)
	{
		array_size = member->vector;
		if(member->type < MARSHAL_TYPE_CUSTOM_ID_START)
			array_size = member->vector << type_size;
		data[0] |= 1 << MARSHAL_MPEB_DEFAULT_ENABLE;
	} else
		array_size = 0;

	if(member->comment != NULL && member->comment[0] != '\0')
	{
		data[0] |= 1 << MARSHAL_MPEB_COMMENT_ENABLE;
		end = d + 1024 - MARSHAL_STRUCT_MEMBER_MIN_SIZE - array_size - sizeof(double) * 2;
		while(d < end && *member->comment != '\0')
			*d++ = *member->comment++;
		*d++ = '\0';
	}
	if(member->has_range != NULL)
	{
		data[0] |= 1 << MARSHAL_MPEB_RANGE_ENABLE;		
		if(member->type >= MARSHAL_TYPE_BOUND_UINT8 && member->type <= MARSHAL_TYPE_BOUND_UINT64)
		{
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_write((uint8 *)&member->range, d, (uint8)((MARSHAL_TYPE_REAL64 << 4) | MARSHAL_TYPE_REAL64), 2);
#else
			memcpy(d, range, sizeof(double) * 2);
#endif
			d += sizeof(double) * 2;
		} else
		{
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_write((uint8 *)&member->range, d, (uint8)((member->type << 4) | member->type), 2);
#else
			memcpy(d, range, marshal_type_size[type] << 1);
#endif
			d += marshal_type_size[member->type] << 1;
		}
	}

	if(member->has_default)
	{
#ifndef MARSHAL_LITTLE_ENDIAN
		marshal_generated_conversion_write((uint8 *)&member->default_value, d, (uint8)((member->type << 4) | member->type), member->vector);
#else
		memcpy(d, default_value, vector << type_size);
#endif
		d += array_size;
	}
	size = d - data;
	data[MARSHAL_MPLO_MEMBER_SIZE] = (uint8)(size & 0xFF);
	data[MARSHAL_MPLO_HEADER] |= (uint8)((size >> (8 - MARSHAL_MPEB_EXTENDED_MEMBER_SIZE)) & (3 << MARSHAL_MPEB_EXTENDED_MEMBER_SIZE));
	return size;
}



size_t marshal_member_pack_sizeof(MarshalTypeID type, uint32 vector, char *name, uint32 unit, MarshalStructMemberRange *range, void *default_value, char *comment)
{
	size_t size, type_size;
	uint i;
	size = MARSHAL_MPLO_NAME;
	size += type > 255;
	for(i = 0; name[i] != '\0' && i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1; i++);
	size += 4; 
	if(i > 3)
		size += i - 3;

	if(unit != 0)
	{
		if(unit < 256)
			size++;
		else if(unit < 1 << 16)
			size += sizeof(uint16);
		else
			size += sizeof(uint32);
	}
	if(comment != 0 && comment[0] != '\0')
	{
		for(i = 0; comment[i] != '\0'; i++);
		size += i + 1;
	}

	if(range != NULL)
	{
		if(type >= MARSHAL_TYPE_BOUND_UINT8 && type <= MARSHAL_TYPE_BOUND_UINT64)
			size += sizeof(double) * 2;
		else
			size += marshal_type_size[type] << 1;
	}

	if(default_value)
	{
		if(type < MARSHAL_TYPE_CUSTOM_ID_START)
			size += vector << marshal_type_shift[type];
		else
			size += vector;
	}
	if(size > 1024 + MARSHAL_STRUCT_MEMBER_MIN_SIZE)
		return 1024 + MARSHAL_STRUCT_MEMBER_MIN_SIZE;
	return size;
}

size_t marshal_member_pack_sizeof_new(MarshalStructMember *member)
{
	size_t size, type_size;
	uint i;
	size = MARSHAL_MPLO_NAME;
	size += member->type > 255;
	for(i = 0; member->name[i] != '\0' && i < MARSHAL_LIMIT_NAME_SIZE_MAX - 1; i++);
	size += 4;
	if(i > 3)
		size += i - 3;

	if(member->unit != 0)
	{
		if(member->unit < 256)
			size++;
		else if(member->unit < 1 << 16)
			size += sizeof(uint16);
		else
			size += sizeof(uint32);
	}
	if(member->comment != NULL && member->comment[0] != '\0')
	{
		for(i = 0; member->comment[i] != '\0'; i++);
		size += i + 1;
	}

	if(member->has_range)
	{
		if(member->type >= MARSHAL_TYPE_BOUND_UINT8 && member->type <= MARSHAL_TYPE_BOUND_UINT64)
			size += sizeof(double) * 2;
		else
			size += marshal_type_size[member->type] << 1;
	}

	if(member->has_default)
	{
		if(member->type < MARSHAL_TYPE_CUSTOM_ID_START)
			size += member->vector << marshal_type_shift[member->type];
		else
			size += member->vector;
	}
	if(size > 1024 + MARSHAL_STRUCT_MEMBER_MIN_SIZE)
		return 1024 + MARSHAL_STRUCT_MEMBER_MIN_SIZE;
	return size;
}


size_t marshal_member_unpack(uint8 *data, MarshalTypeID *type, uint32 *vector, char **name, uint32 *unit, MarshalStructMemberRange *range, void *default_value, char **comment)
{
	size_t size, data_size;
	uint i, ind, t;
	uint32 size_of32, member_size;
	uint8 *d, header;
	char *n, *end;
	header = data[MARSHAL_MPLO_HEADER];
	*vector = 1;
	data_size = MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
	d = &data[MARSHAL_MPLO_TYPE];
	if(header & (1 << MARSHAL_MPEB_TYPE_EXPANDED))
	{
		*type = (MarshalTypeID)*d++;
		*type |= (MarshalTypeID)*d++ << 8;
		data_size = 1;
	}else
	{
		*type = (MarshalTypeID)*d++;
		if(*type < MARSHAL_TYPE_CUSTOM_ID_START)
			*vector = data_size >> marshal_type_shift[*type];
	}
	*name = d;
	d += 3;
	while(*d != '\0')
		d++;
	d++;
	switch((header >> MARSHAL_MPEB_UNIT_SIZE) & 3)
	{
		case 0 :
			*unit = MARSHAL_MEMBER_UNIT_NONE;
		break;
		case 1 :
			*unit = *d++;
		break;
		case 2 :
			*unit = (uint32)*d++;
			*unit |= ((uint32)*d++) << 8;
		break;
		case 3 :
			*unit = (uint32)*d++;
			*unit |= ((uint32)*d++) << 8;
			*unit |= ((uint32)*d++) << 16;
			*unit |= ((uint32)*d++) << 24;
		break;
	}
	*comment = "";
	if(header & (1 << MARSHAL_MPEB_COMMENT_ENABLE))
		*comment = d;
	member_size = MARSHAL_STRUCT_MEMBER_SIZE(data);
	d = &data[member_size];
	if(default_value)
	{
		d -= data_size;
		if(header & (1 << MARSHAL_MPEB_DEFAULT_ENABLE))
		{
#ifndef MARSHAL_LITTLE_ENDIAN
			if(*type < MARSHAL_TYPE_END_OF_NUMBERS)
				marshal_generated_conversion_read(d, default_value, (uint8)((*type << 4) | *type), *vector);
			else
				memcpy(default_value, d, data_size);
#else
			memcpy(default_value, d, data_size);
#endif
		} else
			memset(default_value, 0, data_size);
	}
	if(header & (1 << MARSHAL_MPEB_RANGE_ENABLE) && range)
	{
		if(type >= MARSHAL_TYPE_BOUND_UINT8 && type <= MARSHAL_TYPE_BOUND_UINT64)
		{
			d -= sizeof(double) * 2;
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_read(d, (uint8 *)range, (uint8)((MARSHAL_TYPE_REAL64 << 4) | MARSHAL_TYPE_REAL64), 2);
#else
			memcpy(range, d, sizeof(double) * 2);
#endif			
		}else
		{
			d -= marshal_type_size[*type] << 1;
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_read(d, (uint8 *)range, (uint8)((*type << 4) | *type), 2);
#else
			memcpy(range, d, marshal_type_size[type] << 1);
#endif
		}
	}


	return member_size;
}

size_t marshal_member_unpack_new(uint8 *data, MarshalStructMember *member)
{
	size_t size, data_size;
	uint i, ind, t;
	uint32 size_of32, member_size;
	uint8 *d, header;
	char *n, *end;
	header = data[MARSHAL_MPLO_HEADER];
	member->vector = 1;
	data_size = MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
	d = &data[MARSHAL_MPLO_TYPE];
	if(header & (1 << MARSHAL_MPEB_TYPE_EXPANDED))
	{
		member->type = (MarshalTypeID)*d++;
		member->type |= (MarshalTypeID)*d++ << 8;
		data_size = 1;
	} else
	{
		member->type = (MarshalTypeID)*d++;
		if(member->type < MARSHAL_TYPE_CUSTOM_ID_START)
			member->vector = data_size >> marshal_type_shift[member->type];
	}
	member->name = d;
	d += 3;
	while(*d != '\0')
		d++;
	d++;
	switch((header >> MARSHAL_MPEB_UNIT_SIZE) & 3)
	{
		case 0:
			member->unit = MARSHAL_MEMBER_UNIT_NONE;
		break;
		case 1:
			member->unit = *d++;
		break;
		case 2:
			member->unit = (uint32)*d++;
			member->unit |= ((uint32)*d++) << 8;
		break;
		case 3:
			member->unit = (uint32)*d++;
			member->unit |= ((uint32)*d++) << 8;
			member->unit |= ((uint32)*d++) << 16;
			member->unit |= ((uint32)*d++) << 24;
		break;
	}
	member->comment = "";
	if(header & (1 << MARSHAL_MPEB_COMMENT_ENABLE))
		member->comment = d;
	member_size = MARSHAL_STRUCT_MEMBER_SIZE(data);
	d = &data[member_size];
	if(member->has_default = header & (1 << MARSHAL_MPEB_DEFAULT_ENABLE))
	{
		d -= data_size;
#ifndef MARSHAL_LITTLE_ENDIAN
		if(member->type < MARSHAL_TYPE_END_OF_NUMBERS)
			marshal_generated_conversion_read(d, (uint8 *)&member->default_value, (uint8)((member->type << 4) | member->type), member->vector);
		else
			memcpy(d, &member->default_value, data_size);
#else
		memcpy(member->default_value, d, data_size);
#endif
	}

	if(member->has_range = !!(header & (1 << MARSHAL_MPEB_RANGE_ENABLE)))
	{
		if(member->type >= MARSHAL_TYPE_BOUND_UINT8 && member->type <= MARSHAL_TYPE_BOUND_UINT64)
		{
			d -= sizeof(double) * 2;
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_read(&data[member_size - sizeof(double) * 2], (uint8 *)&member->range, (uint8)((MARSHAL_TYPE_REAL64 << 4) | MARSHAL_TYPE_REAL64), 2);
#else
			memcpy(&member->range, d, sizeof(double) * 2);
#endif
			d += sizeof(double) * 2;
		} else
		{
			d -= marshal_type_size[member->type] << 1;
#ifndef MARSHAL_LITTLE_ENDIAN
			marshal_generated_conversion_read(d, (uint8 *)&member->range, (uint8)((member->type << 4) | member->type), 2);
#else
			memcpy(&member->range, d, marshal_type_size[member->type] << 1);
#endif
			d += marshal_type_size[member->type] << 1;
		}
	}



	return member_size;
}


size_t marshal_member_unpack_limited(uint8 *data, uint32 *type, size_t *size_of)
{
	uint size_of32;
	if(data[MARSHAL_MPLO_HEADER] & (1 << MARSHAL_MPEB_TYPE_EXPANDED))
	{
		*type = (MarshalTypeID)data[MARSHAL_MPLO_TYPE];
		*type |= (MarshalTypeID)data[MARSHAL_MPLO_TYPE + 1] << 8;
	}else
		*type = (MarshalTypeID)data[MARSHAL_MPLO_TYPE];
	*size_of = MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
	return MARSHAL_STRUCT_MEMBER_SIZE(data);
}

uint32 marshal_struct_compatibility_score(uint8 *data_from, uint8 *data_to)
{
	uint8 *end_from, *restore;
	uint8 *end_to;
	uint32 unit_from, unit_to;
	MarshalTypeID type_from, type_to, score = 0;
	char  *name_from, *name_to, *d;
	boolean same_name;
	uint i;
	for(i = 0; data_from[MARSHAL_STRUCT_NAME_OFFSET + i] == data_to[MARSHAL_STRUCT_NAME_OFFSET + i] && data_to[MARSHAL_STRUCT_NAME_OFFSET + i] != '\0'; i++);
	same_name = data_from[MARSHAL_STRUCT_NAME_OFFSET + i] == data_to[MARSHAL_STRUCT_NAME_OFFSET + i];

	if(data_from[2] != 0 && data_from[2] == data_to[2]) // same unit
		score += 1 << 16;

	end_from = data_from + MARSHAL_PACK_STRUCT_SIZE_GET(data_from);
	data_from += MARSHAL_STRUCT_HEADER_SIZE(data_from);
	end_to = data_to + MARSHAL_PACK_STRUCT_SIZE_GET(data_to);
	data_to += MARSHAL_STRUCT_HEADER_SIZE(data_to);
	restore = data_to;
	for(;data_from != end_from; data_from += MARSHAL_STRUCT_MEMBER_SIZE(data_from))
	{
		if(data_from[MARSHAL_MPLO_HEADER] & (1 << MARSHAL_MPEB_TYPE_EXPANDED))
		{
			type_from = (MarshalTypeID)data_from[MARSHAL_MPLO_TYPE];
			type_from |= (MarshalTypeID)data_from[MARSHAL_MPLO_TYPE + 1] << 8;
			name_from = (char *)&data_from[MARSHAL_MPLO_NAME + 1];
		} else
		{
			type_from = (MarshalTypeID)data_from[MARSHAL_MPLO_TYPE];
			name_from = (char *)&data_from[MARSHAL_MPLO_NAME];
		}
		switch((data_from[MARSHAL_MPLO_HEADER] >> MARSHAL_MPEB_UNIT_SIZE) & 3)
		{
			case 0:
			unit_from = MARSHAL_MEMBER_UNIT_NONE;
			break;
			case 1:
			d = name_from;
			while(*d++ != '\0');
			unit_from = *d++;
			break;
			case 2:
			d = name_from;
			while(*d++ != '\0');
			unit_from = (uint32)*d++;
			unit_from |= ((uint32)*d++) << 8;
			break;
			case 3:
			d = name_from;
			while(*d++ != '\0');
			unit_from = (uint32)*d++;
			unit_from |= ((uint32)*d++) << 8;
			unit_from |= ((uint32)*d++) << 16;
			unit_from |= ((uint32)*d++) << 24;
			break;
		}


		for(data_to = restore; data_to != end_to; data_to += MARSHAL_STRUCT_MEMBER_SIZE(data_to))
		{
			if(data_to[MARSHAL_MPLO_HEADER] & (1 << MARSHAL_MPEB_TYPE_EXPANDED))
			{
				type_to = (MarshalTypeID)data_to[MARSHAL_MPLO_TYPE];
				type_to |= (MarshalTypeID)data_to[MARSHAL_MPLO_TYPE + 1] << 8;
				name_to = (char *)&data_to[MARSHAL_MPLO_NAME + 1];
			}else
			{
				type_to = (MarshalTypeID)data_to[MARSHAL_MPLO_TYPE];
				name_to = (char *)&data_to[MARSHAL_MPLO_NAME];
			}
			if(MARSHAL_TYPES_ARE_CONVERTABLE(type_from, type_to))
			{
				switch((data_to[MARSHAL_MPLO_HEADER] >> MARSHAL_MPEB_UNIT_SIZE) & 3)
				{
					case 0:
						unit_to = MARSHAL_MEMBER_UNIT_NONE;
					break;
					case 1:
						d = name_to;
						while(*d++ != '\0');
						unit_to = *d++;
					break;
					case 2:
						d = name_to;
						while(*d++ != '\0');
						unit_to = (uint32)*d++;
						unit_to |= ((uint32)*d++) << 8;
					break;
					case 3:
						d = name_to;
						while(*d++ != '\0');
						unit_to = (uint32)*d++;
						unit_to |= ((uint32)*d++) << 8;
						unit_to |= ((uint32)*d++) << 16;
						unit_to |= ((uint32)*d++) << 24;
					break;
				}
				if(unit_to != 0 && unit_to == unit_from)
				{
					if(same_name)
						return 1 << 30;
					score += 1;
				}
				if(name_to[0] == name_from[0] &&
					name_to[1] == name_from[1] &&
					name_to[2] == name_from[2] &&
					name_to[3] == name_from[3])
				{
					i = 0;
					if(name_to[3] != 0)
						for(i = 4; name_to[i] != '\0' && name_to[i] == name_from[i]; i++);
					if(name_to[i] == name_from[i])
					{
						if(same_name)
							return 1 << 30;
						score += 2;
					}
				}
			}
		}
	}
	if(score)
		return score + 10;
	return score;
}



size_t marshal_member_skip_to_end(uint8 *data, size_t size)
{
	uint8 *end, *header, *d;
	MarshalTypeID type;
	size_t output = 0, data_size, alignment, alignment_max = 0;
	MarshalMemoryLayout *layout;
	end = data + size;
	while(data < end)
	{
		output += MARSHAL_STRUCT_MEMBER_SIZE_OF(data);
		data += MARSHAL_STRUCT_MEMBER_SIZE(data);
	}
	return output;
}
/*
size_t marshal_member_name(uint8 *data, char **name, size_t *size_of)
{
	size_t i, size;
	uint32 data_size;
	if(data[MARSHAL_MPLO_DATA_SIZE_EXPANDED] & (1 << 3))
	{
		memcpy(&data_size, &data[MARSHAL_MPLO_DYNMIC_START], sizeof(uint32));
		size = MARSHAL_MPLO_DYNMIC_START + sizeof(uint32);
	}else
	{
		data_size = (uint32)data[MARSHAL_MPLO_DYNMIC_START] + 1;
		size = MARSHAL_MPLO_DYNMIC_START + sizeof(uint8);
	}	
	if(data[MARSHAL_MPLO_UNIT_EXPANDED] & (1 << 4))
		size += sizeof(uint32);
	else
		size += sizeof(uint8);
	*name = &data[size];
	while(data[size++] != '\0');
	
	if(data[MARSHAL_MPLO_COMMENT] & (1 << 5))
		while(data[size++] != '\0');
	if(data[MARSHAL_MPLO_DEFAULT_ENABLE] & (1 << 2))
		size += data_size;
	*size_of = data_size;
	return size;
}
*/
size_t marshal_member_validate(uint8 *data, size_t size, boolean silent)
{
	size_t expected_size;
	if(size < MARSHAL_STRUCT_MEMBER_MIN_SIZE)
	{

		return 0;
	}
	expected_size =	MARSHAL_STRUCT_MEMBER_SIZE(data);
	if(expected_size > size)
	{
		return 0;
	}
	return expected_size;

}



void marshal_struct_member_test()
{
	uint8 test_buffer[1024];
	uint32 type_in, type_out;
	uint indirection_in, indirection_out;
	uint32 vector_in, vector_out;
	char *name_in,*name_out;	
	uint32 unit_in, unit_out;
	void *default_value_in, *default_value_out;
	char *comment_in, *comment_out;
	size_t size_of_out;
	size_t size, expected_size, alignment;
	uint i, j, seed = 0;

	for(i = 0; i < 1000; i++)
	{
		if(marshal_code_gen_randf(seed++) < 0.75)
			indirection_in = 0;
		else
			indirection_in = 1 + marshal_code_gen_randi(seed++) % 3;


		if(marshal_code_gen_randf(seed++) < 0.5)
			type_in = marshal_code_gen_randi(seed++) % MARSHAL_TYPE_END_OF_KNOWN;
		else
			type_in = MARSHAL_TYPE_CUSTOM_ID_START + (marshal_code_gen_randi(seed++) % 200);

		if(type_in >= MARSHAL_TYPE_CUSTOM_ID_START && (type_in & 2) == 0 && indirection_in == 0)
			indirection_in = 1;

		if(marshal_code_gen_randf(seed++) < 0.5)
			vector_in = 1;
		else
			vector_in = 1 + (marshal_code_gen_randi(seed++) % 20);

		name_in = "Hello";

		if(marshal_code_gen_randf(seed++) < 0.5)
			unit_in = marshal_code_gen_randi(seed++) & 0xFF;
		else
			unit_in = marshal_code_gen_randi(seed++);

		default_value_in = NULL;

		if(marshal_code_gen_randf(seed++) < 0.5)
			comment_in = "My comment";
		else
			comment_in = NULL;

		expected_size = marshal_member_pack_sizeof(type_in, vector_in, name_in, unit_in, NULL, default_value_in, comment_in);
		if(expected_size > 1024)
			printf("MARSHAL Error: uses more space than available.\n");
		size = marshal_member_pack(test_buffer, type_in, vector_in, name_in, unit_in, NULL, default_value_in, comment_in);
		if(expected_size != size)
			printf("MARSHAL Error: packed size and size_of size do not match.\n");

		size = marshal_member_validate(test_buffer, expected_size, FALSE);
		if(size == 0)
			break;
		size = marshal_member_unpack(test_buffer, &type_out, &vector_out, &name_out, &unit_out, NULL, &default_value_out, &comment_out);
		if(expected_size != size)
			printf("MARSHAL Error: unpacked size and size_of size do not match.\n");	
		if(type_in != type_out ||
			vector_in != vector_out ||
			unit_in != unit_out)
		{
			printf("MARSHAL Error: input and output_doesnt match.\n");
		}
		for(j = 0; name_in[j] != '\0' && name_in[j] == name_out[j]; j++);
		if(name_in[j] != name_out[j])
			printf("MARSHAL Error: names do not match.\n");

		if((comment_in == NULL) != (comment_out == NULL))
			printf("MARSHAL Error: comments do not match.\n");
		if(comment_in != NULL)
		{
			for(j = 0; comment_in[j] != '\0' && comment_in[j] == comment_out[j]; j++);
			if(comment_in[j] != comment_out[j])
				printf("MARSHAL Error: comments do not match.\n");
		}		
	}
	i += 0;

	/*
	{
		float f;
		uint32 u, *p;
		union{
			float f;
			uint32 u;
		}types;
		f = 3.14;
		u = *(uint32 *)&f; // BAD illegal!

		memcpy(&u, &f, sizeof(uint32)); // ~ Legal!

		p = malloc(sizeof(uint32));	
		memcpy(p, &f, sizeof(uint32));
		u = *p; // NOT Legal!


		types.f = 3.14; // Legal!
		u = types.u;

		types.f = 3.14;
		p = &types.u;
		u = *p; // NOT Legal!
	
	
	
		float f;
		uint *p;
		p = &f;
		*p = 42;
		f = 3.14;

		return 42; // *p;

	
	
	
	
	
	
	}*/

	


}



