
#include <string.h>
#include "forge.h"
#include "marshal.h"
 

#define QUIET_KEY_SIZE 31

typedef struct{
	uint64 key_registers[QUIET_KEY_SIZE];
	uint pos[3];
	uint64 distance;
}QStream;

#define REGISTER_COUNT_BITS 3
#define REGISTER_COUNT (1 << REGISTER_COUNT_BITS)

void quiet_check_sum_small(uint64 *output, uint8 *data, uint64 length)
{
	uint64 pos_a, pos_b, pos_c, decider;
	uint64 i, read, block_count;
	memcpy(&read, data, sizeof(uint64));
	decider = read ^ length;
	for(i = 0; i < 1 << REGISTER_COUNT_BITS; i++)
	{
		output[i] = decider;
		decider = (decider << 63) | (decider >> 1);
	}
	block_count = length >> 3;
	for(i = 0; i < block_count; i++)
	{
		pos_a = decider & ((1 << REGISTER_COUNT_BITS) - 1);
		pos_b = (decider >> REGISTER_COUNT_BITS) & ((1 << REGISTER_COUNT_BITS) - 1);
		pos_c = (decider >> (REGISTER_COUNT_BITS * 2)) & ((1 << REGISTER_COUNT_BITS) - 2);
		pos_c |= (~pos_b) & 0x1;
		output[pos_c] = decider = (output[pos_c] << 63) | (output[pos_c] >> 1);
		memcpy(&read, data, sizeof(uint64));
		data += sizeof(uint64); 
		output[pos_b] ^= output[pos_c] ^ read;
		output[pos_a] ^= i++;
	}
	pos_a = 0;
	memcpy(&pos_a, data, length & 7);
	output[decider & ((1 << REGISTER_COUNT_BITS) - 1)] ^= pos_a;
}

uint64 *marshal_sections(uint8 *data, uint64 stack_buffer[(REGISTER_COUNT + 1) * 16], size_t length, uint *output_length, uint section_size_bits)
{
	uint64 pos_a, pos_b, pos_c, decider, allocated;
	uint64 *output, *next;
	union{
		uint8 bytes[4];
		uint32 sum;
	}registers;
	size_t i, j, count = 0, last = 0, largest = 0;
	uint8 value = 15;
	uint32 mask, test, byte_mask;
	byte_mask = (1 << section_size_bits) - 1;

	mask = (byte_mask << 0) | (byte_mask << 8) | (byte_mask << 16) | (byte_mask << 24);
	test = (byte_mask << 0) | (byte_mask << 8) | (byte_mask << 16) | (byte_mask << 24);
	test = 0;
	if(stack_buffer != NULL)
	{
		allocated = 16;
		output = stack_buffer;
	}else
	{
		allocated = (length >> 16) + (length >> 17) + 4;
		output = malloc(sizeof(uint64) * allocated * (REGISTER_COUNT + 1) * 16);
	}

	for(i = 0; i + 256 < length;)
	{
		registers.sum = 0;
		for(j = 0; j < 256; j++)
			registers.bytes[j & 3] ^= data[j];
		i += 256;
		while(i < length)
		{
			registers.bytes[i & 3] ^= data[i - 256];
			registers.bytes[i & 3] ^= data[i];
			i++;
			if((registers.sum & mask) == test)
			{
				start_packing_checksum :
				if(count == allocated)
				{
					if(output == stack_buffer)
					{
						if(allocated < (length >> 16) + (length >> 17) + 4)
							allocated = (length >> 16) + (length >> 17) + 4;
						else
							allocated <<= 1;
						output = malloc(sizeof(uint64) * allocated * (REGISTER_COUNT + 1) * 16);		
						if(output == NULL)
							return NULL;
						memcpy(output, stack_buffer, count * (REGISTER_COUNT + 1) * 16);
					}else
					{
						allocated <<= 1;
						next = realloc(output, sizeof(uint64) * allocated * (REGISTER_COUNT + 1) * 16);
						if(next == NULL)
						{
							free(output);
							return NULL;
						}
						output = next;
					}
				}
				quiet_check_sum_small(&output[count * (REGISTER_COUNT + 1)], &data[last], i - last);
				output[count * (REGISTER_COUNT + 1) + REGISTER_COUNT] = i - last;
				last = i;
				count++;
				break;
			}
		}
	}
	if(last != i)
		goto start_packing_checksum;
	*output_length = count;
	return output;
}


void parallax_shared_encrypt_spin(uint8 *hash, uint32 length)
{
	uint8 pos_a, pos_b, pos_c, old_a, distance = 0;
	uint32 i;
	pos_a = hash[0] & 15;
	pos_b = hash[1] & 15;
	pos_c = hash[2] & 15;
	for(i = 0; i < length; i++)
	{
		old_a = pos_a;
		pos_a = hash[pos_b] & 15;
		pos_b = (pos_a + (hash[pos_c] >> 3)) & 15;
		if(pos_a == pos_b)
			pos_b = (pos_b + 1) & 15;
		pos_c = (pos_a + (hash[old_a] >> 1)) & 15;
		hash[pos_c] ^= hash[pos_a] ^ hash[pos_b];
		hash[pos_a] = (hash[pos_a] << 7) | (hash[pos_a] >> 1);
		hash[distance & 15] ^= distance;
		distance++;
	}
}








void marshal_sections_clean(uint8 *data, size_t length)
{
	union{
		uint8 bytes[4];
		uint32 sum;
	}registers;
	size_t i, j, count = 0, last = 0, largest = 0;
	uint8 value = 15;
	uint32 mask, test;
	mask = (15 << 0) | (15 << 8) | (15 << 16) | (15 << 24);
	test = (15 << 0) | (15 << 8) | (15 << 16) | (15 << 24);
	test = 0;

	for(i = 0; i + 256 < length; i++)
	{
		registers.sum = 0;
		for(j = 0; j < 256; j++)
			registers.bytes[j & 3] ^= data[j];
		i += 256;
		for(; i < length; i++)
		{
			registers.bytes[i & 3] ^= data[i - 256];
			registers.bytes[i & 3] ^= data[i];
			//		printf("sum %u\n", (uint)registers.sum);
			if((registers.sum & mask) == test)
			{
				//	printf("found gap %u %u\n", (uint)i, (uint)(i - last));
				//	printf("found gap %u\n", (uint)(i - last));
				if(largest < i - last)
				{
					largest = i - last;
					//		printf("---------\n", (uint)largest);
				}
				last = i;
				count++;
				break;
			}
		}
	}
	printf("count[%u] %u - average size %u largest %u\n", (uint)length, (uint)count, (uint)(length / count), (uint)largest);
}


void marshal_sections_test(char *file_name)
{
	uint64 stack_buffer[(REGISTER_COUNT + 1) * 16], *output;
	uint i, j, output_length;
	size_t size, checksum_size;
	uint8 *data;
	data = f_text_load(file_name, &size);
	for(i = 2; i <= 8; i++)
	{
		output = marshal_sections(data, stack_buffer, size, &output_length,  i);
		checksum_size = (uint)(output_length * sizeof(uint64) * (REGISTER_COUNT + 1));
		checksum_size = (uint)(output_length * sizeof(uint64) * (4 + 1));
		printf("Level[%u] %u sections, at average %u bytes, checksum size %u (%u.%03u\%)\n", i, output_length, (uint)(size / output_length), checksum_size, (uint)(checksum_size * 100 / size), (uint)(checksum_size * 100000 / size) % 1000);

		if(output != stack_buffer)
			free(output);
	}
	free(data);
}