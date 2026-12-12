#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

void marshal_convert_text_from_number(char string_buffer[64], MarshalTypeID number_type, uint8 *data)
{
	switch(number_type)
	{
		case MARSHAL_TYPE_INT8 :
		{
			int8 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);

		}
		return;
		case MARSHAL_TYPE_INT16 :
		{
			int16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);

		}
		return;
		case MARSHAL_TYPE_INT32 :
		{
			int32 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);

		}
		return;
		case MARSHAL_TYPE_INT64 :
		{
			int64 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%lli", value);

		}
		return;
		case MARSHAL_TYPE_UINT8 :
		{
			uint8 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);

		}
		return;
		case MARSHAL_TYPE_UINT16 :
		{
			uint16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);
		}
		return;
		case MARSHAL_TYPE_UINT32 :
		{
			uint32 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);

		}
		return;
		case MARSHAL_TYPE_UINT64 :
		{
			uint64 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%llu", value);
		}
		return;
		case MARSHAL_TYPE_BOUND_UINT8 :
		{
			uint8 value;
			uint percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint)value * 100) / 255;
			sprintf(string_buffer, "%u\%", percentage);

		}
		return;
		case MARSHAL_TYPE_BOUND_UINT16 :
		{
			uint16 value;
			uint percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint)value * 1000) / ((1 << 16) - 1);
			sprintf(string_buffer, "%u.%u%%", percentage / 10, percentage % 10);
		}
		return;
		case MARSHAL_TYPE_BOUND_UINT32 :
		{
			uint32 value;
			uint64 percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint64)value * 10000) / (((uint64)1 << 32) - 1);
			sprintf(string_buffer, "%llu.%.2llu%%", percentage / 100, percentage % 100);

		}
		return;
		case MARSHAL_TYPE_BOUND_UINT64 :
		{
			uint64 value;
			uint64 percentage;
			memcpy(&value, data, sizeof value);
			value >>= 32;
			percentage = ((uint64)value * 100000) / (((uint64)1 << 32) - 1);
			sprintf(string_buffer, "%llu.%.3llu%%", percentage / 1000, percentage % 1000);
		}
		return;
		case MARSHAL_TYPE_REAL16 :
		{
			uint16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", marshal_float16_to_float32(value));
		}
		return;
		case MARSHAL_TYPE_REAL32 :
		{
			float value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", value);
		}
		return;
		case MARSHAL_TYPE_REAL64 :
		{
			double value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%F", value);
		}
		return;
		case MARSHAL_TYPE_BOOLEAN :
		{
			if(*data)
			{
				string_buffer[0] = 'T';
				string_buffer[1] = 'R';
				string_buffer[2] = 'U';
				string_buffer[3] = 'E';
				string_buffer[4] = '\0';
			}else
			{
				string_buffer[0] = 'F';
				string_buffer[1] = 'A';
				string_buffer[2] = 'L';
				string_buffer[3] = 'S';
				string_buffer[4] = 'E';
				string_buffer[5] = '\0';			
			}
		}
		return;
	}
}

size_t marshal_convert_text(char *text_buffer, size_t buffer_size, MarshalHandleHeader *h, uint8 *data, uint array, MarshalTypeID type)
{
	char string_buffer[64], *string, *buffer_start;
	uint8 *enum_buffer, *end;
	uint i, j, pos = 0;
	end = text_buffer + buffer_size;
	if(data == NULL)
	{
		*text_buffer = '\0';
		return 1;	
	}
	buffer_start = text_buffer;
	switch(type)
	{
		case MARSHAL_TYPE_INT8 :
		{
			int8 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %i", (int)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_INT16 :
		{
			int16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %i", (int)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';

		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_INT32 :
		{
			int32 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %i", (int)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';

		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_INT64 :
		{
			int64 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%lli", value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %lli", value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_UINT8 :
		{
			uint8 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %u", (uint)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_UINT16 :
		{
			uint16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %u", (uint)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_UINT32 :
		{
			uint32 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %u", (uint)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_UINT64 :
		{
			uint64 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%llu", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %llu", (uint)value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_BOUND_UINT8 :
		{
			uint8 value;
			uint percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint)value * 100) / 255;
			sprintf(string_buffer, "%u\%", percentage);		
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					percentage = ((uint)value * 100) / 255;
					sprintf(string_buffer, ", %u\%", percentage);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';

		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_BOUND_UINT16 :
		{
			uint16 value;
			uint percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint)value * 1000) / ((1 << 16) - 1);
			sprintf(string_buffer, "%u.%u%%", percentage / 10, percentage % 10);
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					percentage = ((uint)value * 1000) / ((1 << 16) - 1);
					sprintf(string_buffer, ", %u.%u%%", percentage / 10, percentage % 10);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_BOUND_UINT32 :
		{
			uint32 value;
			uint64 percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint64)value * 10000) / (((uint64)1 << 32) - 1);
			sprintf(string_buffer, "%llu.%.2llu%%", percentage / 100, percentage % 100);
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					percentage = ((uint64)value * 10000) / (((uint64)1 << 32) - 1);
					sprintf(string_buffer, ", %llu.%.2llu%%", percentage / 100, percentage % 100);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_BOUND_UINT64 :
		{
			uint64 value;
			uint64 percentage;
			memcpy(&value, data, sizeof value);
			value >>= 32;
			percentage = ((uint64)value * 100000) / (((uint64)1 << 32) - 1);
			sprintf(string_buffer, "%llu.%.3llu%%", percentage / 1000, percentage % 1000);
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					value >>= 32;
					percentage = ((uint64)value * 100000) / (((uint64)1 << 32) - 1);
					sprintf(string_buffer, ", %llu.%.3llu%%", percentage / 1000, percentage % 1000);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_REAL16 :
		{
			uint16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", marshal_float16_to_float32(value));
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %f", marshal_float16_to_float32(value));
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_REAL32 :
		{
			float value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %f", value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_REAL64 :
		{
			double value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", value);			
			for(j = 0; string_buffer[j] != 0; j++);
			if(text_buffer + j < end)
			{
				memcpy(text_buffer, string_buffer, j);
				text_buffer += j;
				for(i = 1; i < array; i++)
				{
					memcpy(&value, &data[i * sizeof(value)], sizeof value);
					sprintf(string_buffer, ", %f", value);
					for(j = 0; string_buffer[j] != 0; j++);
					if(text_buffer + j < end)
					{
						memcpy(text_buffer, string_buffer, j);
						text_buffer += j;
					}else
						break;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_BOOLEAN :
		{
			if(*data)
			{
				if(text_buffer + 4 <= end)
				{
					text_buffer[0] = 'T';
					text_buffer[1] = 'R';
					text_buffer[2] = 'U';
					text_buffer[3] = 'E';
					text_buffer += 4;
				}
			}else
			{
				if(text_buffer + 5 <= end)
				{
					text_buffer[0] = 'F';
					text_buffer[1] = 'A';
					text_buffer[2] = 'L';
					text_buffer[3] = 'S';
					text_buffer[4] = 'E';
					text_buffer += 5;
				}
			}
			data++;
			for(i = 1; i < array; i++)
			{
				if(*data++)
				{
					if(text_buffer + 6 > end)
						break;					
					text_buffer[0] = ',';
					text_buffer[1] = ' ';
					text_buffer[2] = 'T';
					text_buffer[3] = 'R';
					text_buffer[4] = 'U';
					text_buffer[5] = 'E';
					text_buffer += 6;
				}else
				{
					if(text_buffer + 7 > end)
						break;	
					text_buffer[0] = ',';
					text_buffer[1] = ' ';
					text_buffer[2] = 'F';
					text_buffer[3] = 'A';
					text_buffer[4] = 'L';
					text_buffer[5] = 'S';
					text_buffer[6] = 'E';
					text_buffer += 7;
				}
			}
			*text_buffer++ = '\0';
		}
		return text_buffer - buffer_start;
		case MARSHAL_TYPE_TEXT :
			for(i = 0; i < buffer_size - 1 && data[i] != '\0'; i++);
			memcpy(text_buffer, data, i);
			memset(&text_buffer[i], 0, buffer_size - i);
		return buffer_size;

	}
	if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
	{
		if((enum_buffer = marshal_handle_parse_enum_find(h, type)) == NULL)
		{
			*text_buffer = '\0';
			return 1;
		}
		string = marshal_pack_enum_enum_get(enum_buffer, *data);		
		for(j = 0; string[j] != 0; j++);
		if(text_buffer + j < end)
		{
			memcpy(text_buffer, string, j);
			text_buffer += j;
			for(i = 1; i < array; i++)
			{
				string = marshal_pack_enum_enum_get(enum_buffer, *data);
				for(j = 0; string[j] != 0; j++);
				j += 2;
				if(text_buffer + j < end)
				{
					text_buffer[pos++] = ',';
					text_buffer[pos++] = ' ';
					memcpy(text_buffer, string, j);
					text_buffer += j;
				}else
					break;
			}
		}
		*text_buffer++ = '\0';
		return buffer_size;
	}

	if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
	{
		if((enum_buffer = marshal_handle_parse_enum_find(h, type)) == NULL)
		{
			*text_buffer = '\0';
			return 1;
		}
		string = marshal_pack_enum_enum_get(enum_buffer, *data);		
		for(j = 0; string[j] != 0; j++);
		if(text_buffer + j < end)
		{
			memcpy(text_buffer, string, j);
			text_buffer += j;
			for(i = 1; i < array; i++)
			{
				string = marshal_pack_enum_enum_get(enum_buffer, *data);
				for(j = 0; string[j] != 0; j++);
				j += 2;
				if(text_buffer + j < end)
				{
					text_buffer[pos++] = ',';
					text_buffer[pos++] = ' ';
					memcpy(text_buffer, string, j);
					text_buffer += j;
				}else
					break;
			}
		}
		*text_buffer = '\0';
		return buffer_size;
	}
#ifdef MARSHAL_DEBUG
	printf("Marshal Error: converting a type to text that cant be converted\n");
#endif
	*text_buffer = '\0';
	return 1;
}

size_t marshal_convert_text_length(MarshalHandleHeader *h, uint8 *data, uint array, MarshalTypeID type)
{
	char string_buffer[64], *string;
	size_t buffer_size = 0;
	uint8 *enum_buffer;
	uint i, j, pos = 0;
	if(data == NULL)
		return 1; 
	switch(type)
	{
		case MARSHAL_TYPE_INT8 :
		{
			int8 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%i", (int)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_INT16 :
		{
			int16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%i", (int)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_INT32 :
		{
			int32 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%i", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%i", (int)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_INT64 :
		{
			int64 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%lli", (int)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%lli", (int)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_UINT8 :
		{
			uint8 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%u", (uint)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_UINT16 :
		{
			uint16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%u", (uint)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_UINT32 :
		{
			uint32 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%u", (uint)value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%u", (uint)value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_UINT64 :
		{
			uint64 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%llu", value);			
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%llu", value);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_BOUND_UINT8 :
		{
			uint8 value;
			uint percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint)value * 100) / 255;
			sprintf(string_buffer, "%u\%", percentage);		
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				percentage = ((uint)value * 100) / 255;
				sprintf(string_buffer, ", %u\%", percentage);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_BOUND_UINT16 :
		{
			uint16 value;
			uint percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint)value * 1000) / ((1 << 16) - 1);
			sprintf(string_buffer, "%u.%u%%", percentage / 10, percentage % 10);	
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				percentage = ((uint)value * 1000) / ((1 << 16) - 1);
				sprintf(string_buffer, "%u.%u%%", percentage / 10, percentage % 10);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_BOUND_UINT32 :
		{
			uint32 value;
			uint64 percentage;
			memcpy(&value, data, sizeof value);
			percentage = ((uint64)value * 10000) / (((uint64)1 << 32) - 1);
			sprintf(string_buffer, "%llu.%.2llu%%", percentage / 100, percentage % 100);
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				percentage = ((uint64)value * 10000) / (((uint64)1 << 32) - 1);
				sprintf(string_buffer, "%llu.%.2llu%%", percentage / 100, percentage % 100);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_BOUND_UINT64 :
		{
			uint64 value;
			uint64 percentage;
			memcpy(&value, data, sizeof value);
			value >>= 32;
			percentage = ((uint64)value * 100000) / (((uint64)1 << 32) - 1);
			sprintf(string_buffer, "%llu.%.3llu%%", percentage / 1000, percentage % 1000);
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				value >>= 32;
				percentage = ((uint64)value * 100000) / (((uint64)1 << 32) - 1);
				sprintf(string_buffer, "%llu.%.3llu%%", percentage / 1000, percentage % 1000);
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_REAL16 :
		{
			uint16 value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", marshal_float16_to_float32(value));
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%f", marshal_float16_to_float32(value));
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_REAL32 :
		{
			float value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", value);	
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%f", value);	
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_REAL64 :
		{
			double value;
			memcpy(&value, data, sizeof value);
			sprintf(string_buffer, "%f", value);	
			for(j = 0; string_buffer[j] != 0; j++);
			buffer_size = j;
			for(i = 1; i < array; i++)
			{
				memcpy(&value, &data[i * sizeof(value)], sizeof value);
				sprintf(string_buffer, "%f", value);	
				for(j = 0; string_buffer[j] != 0; j++);
				buffer_size += j + 2;
			}
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_BOOLEAN :
		{
			buffer_size = 0;
			for(i = 0; i < array; i++)
				if(!(*data++))
					buffer_size++;
			buffer_size += (array << 2) + ((array - 1) << 1);			
		}
		return buffer_size + 1;
		case MARSHAL_TYPE_TEXT :
			for(i = 0; data[i] != '\0' && i < array; i++);
			buffer_size += i;
		return buffer_size + 1;
	}
	if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
	{
		if((enum_buffer = marshal_handle_parse_enum_find(h, type)) == NULL)
		{
			return 1;
		}
		string = marshal_pack_enum_enum_get(enum_buffer, *data);		
		for(j = 0; string[j] != 0; j++);
		buffer_size += j;
		for(i = 1; i < array; i++)
		{
			string = marshal_pack_enum_enum_get(enum_buffer, data[i]);
			for(j = 0; string[j] != 0; j++);
				j += 2;
			buffer_size += j;
		}
		return buffer_size + 1;
	}

	if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
	{
		if((enum_buffer = marshal_handle_parse_enum_find(h, type)) == NULL)
		{
			return 1;
		}
		string = marshal_pack_enum_enum_get(enum_buffer, *data);	
		for(j = 0; string[j] != 0; j++);
		buffer_size += j;
		for(i = 1; i < array; i++)
		{
			string = marshal_pack_enum_enum_get(enum_buffer, data[i]);
			for(j = 0; string[j] != 0; j++);
				j += 2;
			buffer_size += j;
		}
		return buffer_size + 1;
	}
#ifdef MARSHAL_DEBUG
	printf("Marshal Error: converting a type to text that cant be converted\n");
#endif
	return 1;
}