#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"


extern void (*marshal_generated_lookup_table[])(void *read, void *write, MarshalConvertParam *param);
extern void (*marshal_generated_lookup_table_vector[])(void *read, void *write, MarshalConvertParam *param);
extern void (*marshal_generated_lookup_table_padding[])(void *read, void *write, MarshalConvertParam *param);
extern void (*marshal_generated_lookup_table_vector_padding[])(void *read, void *write, MarshalConvertParam *param);

void marshal_convert_clear_func(uint8 *read, uint8 *write, MarshalConvertParam *param)
{
	memset(write, 0, param->size);
}

void marshal_convert_copy_func(uint8 *read, uint8 *write, MarshalConvertParam *param)
{
	memcpy(write, read, param->size);
}

void marshal_convert_copy_and_pad_func(uint8 *read, uint8 *write, MarshalConvertParam *param)
{
	memcpy(write, read, param->size);
	memset(&write[param->size], 0, param->padding);
}




/*
void marshal_convert_indirection_marshal_marshal(uint8 *read, uint8 *write, MarshalConvertParam *param)
{
	MarshalConvertParam inner_param;
	size_t content_size, read_type_shift, read_type_size, tmp;
	MarshalTypeID allocation_type;
	MarshalAllocationID allocation_id;
	uint8 *read_tmp, *write_tmp, *pointer;
	uint i;
	read_type_shift = marshal_type_shift[param->read_type];
	read_type_size = marshal_type_size[param->read_type];
	for(i = 0; i < param->size; i++)
	{
		if(TRUE) // read_indirect
		{
			memcpy(&allocation_id, read, sizeof(MarshalAllocationID));
			read += sizeof(MarshalAllocationID); 
			read_tmp = marshal_allocation_get(param->from, allocation_id, &content_size, &allocation_type);
			if(read != NULL || allocation_type != param->read_type)
			{
				content_size >>= read_type_shift;
			}else
			{
				if(TRUE) // write indirect
				{
					if(FALSE) // write Memory
					{
						memset(write, 0, sizeof(void *));
						write += sizeof(void *);
					}else
					{
						memset(write, 0, sizeof(MarshalAllocationID));
						write += sizeof(MarshalAllocationID);
					}
				}else
				{
					memset(write, 0, marshal_type_size[param->write_type]);
					write += marshal_type_size[param->write_type];
				}				
				continue;
			}
		}else
		{
			read_tmp = read;
			read += read_type_size;
		}

		if(TRUE) // write indirect
		{
			if(FALSE) // write Memory
			{

			}else
			{
				memcpy(&allocation_id, write, sizeof(MarshalAllocationID));
				if(allocation_id != 0 && (write_tmp = marshal_allocation_get(param->to, allocation_id, &tmp, &allocation_type)) != 0)
				{
					if(tmp >> marshal_type_shift[param->write_type] != content_size)
						write_tmp = marshal_allocation_reallocate(param->to, content_size << marshal_type_shift[param->write_type], allocation_id, FALSE);
				}else
				{
					write_tmp = marshal_allocation_allocate_raw(param->to, content_size << marshal_type_shift[param->write_type], write_type, &allocation_id);
					memcpy(write, &allocation_id, sizeof(MarshalAllocationID));
				}
				write += sizeof(MarshalAllocationID);
			}
		}else
		{
			write_tmp = write;
			write += marshal_type_size[param->write_type];
		}
		inner_param.size = content_size;
		param->inner_func(read_tmp, write_tmp, &inner_param);
	}
}

*/

void *marshal_convert_func_get(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTypeID from_type, uint from_vector, MarshalTypeID to_type, uint to_vector, MarshalConvertParam *param)
{
	void (*func)(uint8 *read, uint8 *write, MarshalConvertParam *param);

	if(from_type == to_type)
	{
		if(to_vector > from_vector)
		{
			param->size = from_vector << marshal_type_shift[to_type];			
			param->padding = (to_vector - from_vector) << marshal_type_shift[to_type];
			return marshal_convert_copy_and_pad_func;
		}
		param->size = to_vector << marshal_type_shift[to_type];
		return marshal_convert_copy_func;
	}
#ifdef MARSHAL_DEBUG
	if(from_type >= 16 || to_type >= 16)
	{
		printf("MARSHAL Debug: You cant convert a non-number in to a number or vice versa\n");
		param->size = 0;
		return marshal_convert_clear_func; 
	}
#endif
	if(to_vector > from_vector)
	{
		param->size = from_vector;
		param->padding = (to_vector - from_vector) << marshal_type_shift[to_type];
		if(param->padding != 0)
		{
			if(param->size == 1)
				return marshal_generated_lookup_table_padding[from_type << 4 | to_type];
			return marshal_generated_lookup_table_vector_padding[from_type << 4 | to_type];
		}
	}else
		param->size = to_vector;
	if(param->size == 1)
		return marshal_generated_lookup_table[from_type << 4 | to_type];
	return marshal_generated_lookup_table_vector[from_type << 4 | to_type];
}


void *marshal_convert_func_simple_get(MarshalHandleHeader *h, MarshalTypeID from_type, uint from_vector, MarshalTypeID to_type, uint to_vector, MarshalConvertParam *param)
{
	void (*func)(uint8 *read, uint8 *write, MarshalConvertParam *param);
	if(from_type == to_type)
	{
		if(to_vector > from_vector)
		{
			param->size = from_vector << marshal_type_shift[to_type];			
			param->padding = (to_vector - from_vector) << marshal_type_shift[to_type];
			return marshal_convert_copy_and_pad_func;
		}
		param->size = to_vector << marshal_type_shift[to_type];
		return marshal_convert_copy_func;
	}
#ifdef MARSHAL_DEBUG
	if(from_type >= 16 || to_type >= 16)
	{
		printf("MARSHAL Debug: You cant convert a non-number in to a number or vice versa\n");
		param->size = 0;
		return marshal_convert_clear_func; 
	}
#endif
	if(to_vector > from_vector)
	{
		param->size = from_vector;
		param->padding = (to_vector - from_vector) << marshal_type_shift[to_type];
		if(param->padding != 0)
		{
			if(param->size == 1)
				return marshal_generated_lookup_table_padding[from_type << 4 | to_type];
			return marshal_generated_lookup_table_vector_padding[from_type << 4 | to_type];
		}
	}else
		param->size = to_vector;
	if(param->size == 1)
		return marshal_generated_lookup_table[from_type << 4 | to_type];
	return marshal_generated_lookup_table_vector[from_type << 4 | to_type];

}
