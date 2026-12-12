
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

size_t marshal_pack_union_pack(uint8 *data, MarshalTypeID id, char *union_name, uint member_count, MarshalTypeID *type_array)
{
	size_t size;
	uint i, count, name_length;
	char *n, *end;
	uint8 *d, *d2;
#ifdef MARSHAL_DEBUG
	if(id < MARSHAL_TYPE_CUSTOM_ID_START || (id & MARSHAL_TYPE_CUSTOM_ID_MASK) != MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION)
	{
		printf("MARSHAL Error: An union has an illegal ID\n");
		return 0;
	}
	if(member_count == 0)
	{
		printf("MARSHAL Error: An union can not have zero members\n");
		return 0;
	}
	if(member_count >= 1 << 16)
	{
		printf("MARSHAL Error: An union can not have more than %u members\n", (1 << 16) - 1);
		return 0;
	}
	for(i = 0; union_name[i] != '\0'; i++);
	if(i >= MARSHAL_LIMIT_NAME_SIZE_MAX - 1)
	{
		printf("MARSHAL Error: An union name can not be longer than MARSHAL_LIMIT_NAME_SIZE_MAX (%u)\n", (uint)MARSHAL_LIMIT_NAME_SIZE_MAX);
		return 0;
	}
	if(member_count >= MARSHAL_LIMIT_MEMBERS_OF_A_UNION)
	{
		printf("MARSHAL Error: An union name can not have more than MARSHAL_LIMIT_MEMBERS_OF_A_UNION (%u)\n", (uint)MARSHAL_LIMIT_MEMBERS_OF_A_UNION);
		return 0;
	}
	count = 0;
	for(i = 0; i < member_count; i++)
	{
		if((type_array[i] != MARSHAL_TYPE_POINTER_NUMBER) &&
			(type_array[i] != MARSHAL_TYPE_POINTER_TEXT) &&
			!MARSHAL_TYPE_IS_STRUCT(type_array[i]))
		{
			printf("MARSHAL Error: An union member has to be of a pointer type. (Illegal type ID: %u)\n", type_array[i]);
			return 0;		
		}
		if(type_array[i] < 256)
			count++;
	}
	if(count > 255)
	{
		printf("MARSHAL Error: Duplicate types in union\n");
		return 0;
	}
#endif
	data[MARSHAL_PUO_HEADER] = MARSHAL_BT_UNION;
	data[MARSHAL_PUO_TYPE_LOW] = (uint8)(id & 0xFF);
	data[MARSHAL_PUO_TYPE_HIGH] = (uint8)((id >> 8) & 0xFF);
	d = &data[MARSHAL_PUO_MEMBER_LIST_8BIT];
	for(i = 0; i < member_count; i++)
		if(type_array[i] < 256)
			*d++ = type_array[i];
	data[MARSHAL_PUO_TYPE_COUNT_SMALL] = d - &data[MARSHAL_PUO_MEMBER_LIST_8BIT];
	if(data[MARSHAL_PUO_TYPE_COUNT_SMALL] != member_count)
	{
		data[MARSHAL_PUO_HEADER] |= 1 << 3;
		d2 = &d[MARSHAL_PUO_MEMBER_LIST_16BIT];
		count = 0;
		for(i = 0; i < member_count; i++)
		{
			if(type_array[i] > 256)
			{
				*d2++ = (uint8)(id & 0xFF);
				*d2++ = (uint8)((id >> 8) & 0xFF);
			}
		}
		count = (d2 - &d[MARSHAL_PUO_MEMBER_LIST_16BIT]) >> 1;
		d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW] = (uint8)(count & 0xFF);
		d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] = (uint8)((count >> 8) & 0xFF);
		d = d2;
	}
	d2 = d;
	while(*union_name != '\0')
		*d2++ = *union_name++;
	*d2++ = '\0';
	count = d2 - data;
	data[MARSHAL_PUO_SIZE_LOW] = (uint8)(count & 0xFF);
	data[MARSHAL_PUO_SIZE_HIGH] = (uint8)((count >> 8) & 0xFF);
	return count;
}

size_t marshal_pack_union_pack_sizeof(char *union_name, uint member_count, MarshalTypeID *type_array)
{
	size_t size, i, count = 0;
	for(size = 0; union_name[size] != '\0'; size++);
	for(i = 0; i < member_count; i++)
		if(type_array[i] < 256)
			count++;
	if(member_count == count)
		return size + 1 + MARSHAL_PUO_MEMBER_LIST_8BIT + member_count;
	return size + 1 + MARSHAL_PUO_MEMBER_LIST_8BIT + member_count + MARSHAL_PUO_MEMBER_LIST_16BIT + (member_count - count);
}

size_t marshal_pack_union_unpack(uint8 *data, char **name, uint *member_count)
{
	uint add, count;
	uint8 *d, *end;
	MarshalTypeID type;

	count = data[MARSHAL_PUO_TYPE_COUNT_SMALL];
	d = data + MARSHAL_PUO_MEMBER_LIST_8BIT + count;
	if(data[MARSHAL_PUO_HEADER] & (1 << 3))
	{
		add = (uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW] |
			((uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] << 8);
		d = &d[MARSHAL_PUO_MEMBER_LIST_16BIT] + (add << 1);
		count += add;
	}
	*member_count = count;
	if(name != NULL)
		*name = d;
	return (size_t)data[MARSHAL_PUO_SIZE_LOW] |
		((size_t)data[MARSHAL_PUO_SIZE_HIGH] << 8);
}

char *marshal_pack_union_unpack_name(uint8 *data)
{
	uint8 *d;
	d = data + MARSHAL_PUO_MEMBER_LIST_8BIT + data[MARSHAL_PUO_TYPE_COUNT_SMALL];
	if(data[MARSHAL_PUO_HEADER] & (1 << 3))
	{
		uint count;
		count = (uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW] |
			((uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] << 8);
		d = &d[MARSHAL_PUO_MEMBER_LIST_16BIT] + (count << 2);
	}
	return (char *)d;
}

uint marshal_union_get_members(uint8 *data, uint start, uint buffer_size, MarshalTypeID *out_buffer)
{
	uint i, count, first_loop = 0, second_loop = 0;
	uint8 *d, *end;
	MarshalTypeID type;
	count = data[MARSHAL_PUO_TYPE_COUNT_SMALL];
	d = &data[MARSHAL_PUO_MEMBER_LIST_8BIT];
	if(start < count)
	{
		d += start;
		if(buffer_size <= count - start)
		{
			for(i = 0; i < buffer_size; i++)
				*out_buffer++ = (MarshalTypeID)*d++;
			return buffer_size;
		}else
		{
			first_loop = count - start;
			for(i = 0; i < first_loop; i++)
				*out_buffer++ = (MarshalTypeID)*d++;			
		}
	}
	if(data[MARSHAL_PUO_HEADER] & (1 << 3))
	{
		d = &data[MARSHAL_PUO_MEMBER_LIST_8BIT] + count;
		second_loop = (uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW] |
					((uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] << 8);
		d = &d[MARSHAL_PUO_MEMBER_LIST_16BIT];
		if(start >= count)
		{
			second_loop -= start - count;
			d += (start - count) << 1;
		}
		if(second_loop > buffer_size - first_loop)
		{
			second_loop = buffer_size - first_loop;
			for(i = 0; i < second_loop; i++)
			{
				*out_buffer++ = (MarshalTypeID)d[0] | ((MarshalTypeID)d[1] << 8);
				d += 2;
			}
			return buffer_size;
		}else
		{
			for(i = 0; i < second_loop; i++)
			{
				*out_buffer++ = (MarshalTypeID)d[0] | ((MarshalTypeID)d[1] << 8);
				d += 2;
			}
			return first_loop + second_loop;
		}
	}else
		return first_loop;
}

boolean marshal_pack_union_member_test(uint8 *data, MarshalTypeID type)
{
	uint8 *d, *end, byte_type;
	d = &data[MARSHAL_PUO_MEMBER_LIST_8BIT];
	end = d + data[MARSHAL_PUO_TYPE_COUNT_SMALL];
	if(type < 256)
	{
		byte_type = (uint8)type;
		while(d != end)
			if(*d++ == byte_type)
				return TRUE;
	}
	if(!(data[MARSHAL_PUO_HEADER] & (1 << 3)))
		return FALSE;
	d = end;
	end = d + ((uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW] |
		((uint)d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] << 8) << 1) + MARSHAL_PUO_MEMBER_LIST_16BIT;
	d += MARSHAL_PUO_MEMBER_LIST_16BIT;
	while(d != end)
	{
		if((((MarshalTypeID)d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW]) |
			((MarshalTypeID)d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] << 8)) == type)
			return TRUE;
		d += 2;
	}
	return FALSE;
}

MarshalTypeID marshal_pack_union_unpack_first_member(uint8 *data)
{
	if(data[MARSHAL_PUO_TYPE_COUNT_SMALL] != 0)
		return (MarshalTypeID)data[MARSHAL_PUO_MEMBER_LIST_8BIT];
	return ((MarshalTypeID)data[MARSHAL_PUO_TYPE_COUNT_SMALL + MARSHAL_PUO_MEMBER_LIST_16BIT] << 8) |
		(MarshalTypeID)data[MARSHAL_PUO_TYPE_COUNT_SMALL + MARSHAL_PUO_MEMBER_LIST_16BIT + 1];
}

size_t marshal_union_validate(uint8 *data, size_t size, boolean silent)
{
	MarshalTypeID type;
	uint8 *d;
	size_t expected_size, size_small, size_large, s;
	if(size < MARSHAL_PUO_MEMBER_LIST_8BIT + 3)
	{
		if(silent)
			printf("MARSHAL Error: An union is too small\n");
		return 0;
	}
	type = (MarshalTypeID)data[MARSHAL_PUO_TYPE_LOW] | ((MarshalTypeID)data[MARSHAL_PUO_TYPE_LOW] << 8);

	if(type < MARSHAL_TYPE_CUSTOM_ID_START || (type & MARSHAL_TYPE_CUSTOM_ID_MASK) != MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION)
	{
		if(silent)
			printf("MARSHAL Error: An union has an illegal ID\n");
		return 0;
	}

	expected_size = (size_t)data[MARSHAL_PUO_SIZE_LOW] | ((size_t)data[MARSHAL_PUO_SIZE_HIGH] << 8);
	if(expected_size > size)
	{
		if(silent)
			printf("MARSHAL Error: An union has an out of bounds size");
		return 0;
	}
	size_small = MARSHAL_PUO_MEMBER_LIST_8BIT + (size_t)data[MARSHAL_PUO_TYPE_COUNT_SMALL];
	if(expected_size < size_small)
	{
		if(silent)
			printf("MARSHAL Error: An union has an out of bounds size");
		return 0;
	}
	expected_size -= size_small;
	d = &data[size_small];
	if(data[MARSHAL_PUO_HEADER] & (1 << 3))
	{
		size_large = (MarshalTypeID)d[MARSHAL_PUO_TYPE_COUNT_LARGE_LOW] | ((MarshalTypeID)d[MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH] << 8);
		s = (size_large << 1) + MARSHAL_PUO_MEMBER_LIST_16BIT;
		if(s > expected_size)
		{
			if(silent)
				printf("MARSHAL Error: An union has an out of bounds size");
			return 0;
		}
		expected_size -= s;
		d += s;
	}
	if(size_large + size_small < 2 + MARSHAL_PUO_MEMBER_LIST_8BIT)
	{
		if(silent)
			printf("MARSHAL Error: An union has less than 2 members");
		return 0;
	}
	for(;expected_size != 0 && *d != '\0'; d++)
		expected_size--;
	if(expected_size != 1)
	{
		if(silent)
			printf("MARSHAL Error: An union name not termionated prioperly");
		return 0;
	}
	return (size_t)data[MARSHAL_PUO_SIZE_LOW] |
		((size_t)data[MARSHAL_PUO_SIZE_HIGH] << 8);
}



void marashal_pack_union_test()
{
	MarshalTypeID type_array[10];
	uint8 data[1024];
	uint i, member_count;
	size_t size, s;
	char *union_name = "MyUnion", *n;
	for(i = 0; i < 10; i++)
		type_array[i] = i;
	size = marshal_pack_union_pack(data, MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION, union_name, 10, type_array);


	if(size != (s = marshal_pack_union_pack_sizeof(union_name, 10, type_array)))
	{
		printf("Error!");
	}


	if(size != (s = MARSHAL_PACK_UNION_SIZE_GET(data)))
	{
		printf("Error!");
	}

	if(size != (s = marshal_union_validate(data, size, FALSE)))
	{
		printf("Error!");
	}

	for(i = 0; i < 10; i++)
		type_array[i] = 256;

	marshal_pack_union_unpack(data, &n, &member_count);

	for(i = 0; i < 10; i++)
		if(type_array[i] != i)
			printf("Error!");
	for(i = 0; n[i] != '\0' && n[i] != union_name[i]; i++);
	if(n[i] != union_name[i])
		printf("Error!");
}