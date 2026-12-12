
#include <string.h>
#include "forge.h"
#include "marshal.h"


typedef enum{
	MARSHAL_UBUE_NEGATIVE_FOUR,
	MARSHAL_UBUE_NEGATIVE_THREE,
	MARSHAL_UBUE_NEGATIVE_TWO,
	MARSHAL_UBUE_NEGATIVE_ONE,
	MARSHAL_UBUE_NOT_USED,
	MARSHAL_UBUE_POSITIVE_ONE,
	MARSHAL_UBUE_POSITIVE_TWO,
	MARSHAL_UBUE_POSITIVE_THREE,
	MARSHAL_UBUE_COUNT
}MarshalUnitBaseUnitExponent;

typedef enum{
	MARSHAL_UBU_METER,
	MARSHAL_UBU_KILOGRAM,
	MARSHAL_UBU_SECOND,
	MARSHAL_UBU_AMPERE,
	MARSHAL_UBU_KELVIN,
	MARSHAL_UBU_MOLE,
	MARSHAL_UBU_CANDELA,
	MARSHAL_UBU_COUNT
}MarshalUnitBaseUnits;

uint32 marshal_units_si_derived_units_pack(MarshalUnitBaseUnitExponent meter, MarshalUnitBaseUnitExponent kilogram, MarshalUnitBaseUnitExponent second, MarshalUnitBaseUnitExponent ampere, MarshalUnitBaseUnitExponent kelvin, MarshalUnitBaseUnitExponent mole, MarshalUnitBaseUnitExponent candela)
{
	uint i, code = 0;
	code = meter;
	code |= kilogram << 3;
	code |= second << 6;
	code |= ampere << 9;
	code |= kelvin << 12;
	code |= mole << 15;
	code |= candela << 18;
	return code;
}



void marshal_units_si_derived_units_print(char *buffer, uint type, boolean asci_only)
{
	MarshalUnitBaseUnitExponent base[MARSHAL_UBU_COUNT];
	char *names[MARSHAL_UBU_COUNT] = {"m", "kg", "s", "A", "K", "mol", "cd"};
	char *names_long[MARSHAL_UBU_COUNT] = {"Meter", "Kilogram", "Second", "Ampere", "Kelvin", "Mole", "Candela"};
	uint i, j, pos = 0, dividors = 0, multiplier = 0;
	for(i = 0; i < MARSHAL_UBU_COUNT; i++)
	{
		base[i] = type % MARSHAL_UBUE_COUNT;
		if(base[i] < MARSHAL_UBUE_NOT_USED)
			dividors++;
		if(base[i] > MARSHAL_UBUE_NOT_USED)
			multiplier++;
		type /= MARSHAL_UBUE_COUNT;
	}
	if(multiplier == 0)
		buffer[pos++] = '1';
	for(i = 0; i < MARSHAL_UBU_COUNT; i++)
	{
		if(base[i] > MARSHAL_UBUE_NOT_USED)
		{
			if(dividors + multiplier == 1)
			{
				for(j = 0; names_long[i][j] != 0; j++)
					buffer[pos++] = names_long[i][j];
			}else
			{
				for(j = 0; names[i][j] != 0; j++)
					buffer[pos++] = names[i][j];
			}
			if(base[i] > MARSHAL_UBUE_POSITIVE_ONE)
			{
				if(asci_only)
				{
					buffer[pos++] = '^';
					buffer[pos++] = '1' + base[i] - MARSHAL_UBUE_POSITIVE_ONE;
				}else
				{
					if(base[i] == MARSHAL_UBUE_POSITIVE_TWO)
					{
						buffer[pos++] = 0xC2;
						buffer[pos++] = 0xB2;
					}else if(base[i] == MARSHAL_UBUE_POSITIVE_THREE)
					{
						buffer[pos++] = 0xC2;
						buffer[pos++] = 0xB3;
					}
				}
			}
		}
	}
	if(dividors != 0)
	{
		buffer[pos++] = 47; /* divider*/
		if(dividors > 1)
			buffer[pos++] = 40; /* round brackets */
		for(i = 0; i < MARSHAL_UBU_COUNT; i++)
		{
			if(base[i] < MARSHAL_UBUE_NOT_USED)
			{
				if(dividors + multiplier == 1)
				{
					for(j = 0; names_long[i][j] != 0; j++)
						buffer[pos++] = names_long[i][j];
				}else
				{
					for(j = 0; names[i][j] != 0; j++)
						buffer[pos++] = names[i][j];
				}
				if(base[i] < MARSHAL_UBUE_NEGATIVE_ONE)
				{
					if(asci_only)
					{
						buffer[pos++] = '^';
						buffer[pos++] = '1' + MARSHAL_UBUE_NEGATIVE_ONE - base[i];
					}else
					{
						if(base[i] == MARSHAL_UBUE_NEGATIVE_TWO)
						{
							buffer[pos++] = 0xC2;
							buffer[pos++] = 0xB2;
						}
						if(base[i] == MARSHAL_UBUE_NEGATIVE_THREE)
						{
							buffer[pos++] = 0xC2;
							buffer[pos++] = 0xB3;
						}
						if(base[i] == MARSHAL_UBUE_NEGATIVE_FOUR)
						{
							buffer[pos++] = 0xE2;
							buffer[pos++] = 0x81;
							buffer[pos++] = 0xB4;
						}
					}
				}
			}
		}
		if(dividors > 1)
			buffer[pos++] = 41; /* round brackets */
	}
	buffer[pos] = 0;
}

typedef struct{
	const char *name;
	uint32 unit;
}MarshalISUnit;

void marshal_units_si_derived_units_generate()
{
	uint unit;
	printf("MarshalISUnit marshal_named_compound_units[] = {\n");
	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_POSITIVE_ONE, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_NOT_USED, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_NOT_USED); // candela
	printf("\t\t\t\t\"meter\", %u,\n", unit);
	printf("\t\t\t\t\"m\", %u,\n", unit);
	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_POSITIVE_ONE, // kilogram
												MARSHAL_UBUE_NOT_USED, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_NOT_USED); // candela
	printf("\t\t\t\t\"kilo\", %u,\n", unit);
	printf("\t\t\t\t\"kg\", %u,\n", unit);
	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_POSITIVE_ONE, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_NOT_USED); // candela
	printf("\t\t\t\t\"second\", %u,\n", unit);
	printf("\t\t\t\t\"s\", %u,\n", unit);

	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_NOT_USED, // second
												MARSHAL_UBUE_POSITIVE_ONE, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_NOT_USED); // candela
	printf("\t\t\t\t\"ampere\", %u,\n", unit);
	printf("\t\t\t\t\"a\", %u,\n", unit);

	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_NOT_USED, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_POSITIVE_ONE, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_NOT_USED); // candela
	printf("\t\t\t\t\"kelvin\", %u,\n", unit);
	printf("\t\t\t\t\"k\", %u,\n", unit);
	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_NOT_USED, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_POSITIVE_ONE, // mole
												MARSHAL_UBUE_NOT_USED); // candela
	printf("\t\t\t\t\"mole\", %u,\n", unit);
	printf("\t\t\t\t\"mol\", %u,\n", unit);
	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_NOT_USED, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_POSITIVE_ONE); // candela
	printf("\t\t\t\t\"candela\", %u,\n", unit);
	printf("\t\t\t\t\"cd\", %u,\n", unit);

/* common derived types */

	unit = marshal_units_si_derived_units_pack(MARSHAL_UBUE_NOT_USED, // meter
												MARSHAL_UBUE_NOT_USED, // kilogram
												MARSHAL_UBUE_NEGATIVE_ONE, // second
												MARSHAL_UBUE_NOT_USED, // ampere
												MARSHAL_UBUE_NOT_USED, // kelvin
												MARSHAL_UBUE_NOT_USED, // mole
												MARSHAL_UBUE_NOT_USED); // candela

	printf("\t\t\t\t\"hertz\", %u\n", unit);	
	printf("\t\t\t\t\"hz\", %u", unit);	
	printf("};\n");	
	printf("};");
}

#define MARSHAL_NAMED_COMPOUND_UNIT_COUNT 15
MarshalISUnit marshal_named_compound_units[] = {
                                "meter", 71582789,
                                "m", 71582789,
                                "kilo", 71582804,
                                "kg", 71582804,
                                "second", 71583044,
                                "s", 71583044,
                                "ampere", 71586884,
                                "a", 71586884,
                                "kelvin", 71648324,
                                "k", 71648324,
                                "mole", 72631364,
                                "mol", 72631364,
                                "candela", 88360004,
                                "cd", 88360004,
                                "hertz", 71582532};



uint32 marshal_units_si_unit_parse(char *buffer)
{
	MarshalUnitBaseUnits unit;
	char *b, name[16];
	uint i, j, k;
	int components[MARSHAL_UBU_COUNT] = {0, 0, 0, 0, 0, 0, 0}, add[MARSHAL_UBU_COUNT], power = 1;
	uint32 found, best;
	for(i = 0; buffer[i] != 0; i++)
	{	
		if(buffer[i] > ' ')
		{
			if(buffer[i] == '*')
			{
			}else if(buffer[i] == '/')
			{
				power = -1;
			}else if((buffer[i] >= 'a' && buffer[i] <= 'z') || 
						(buffer[i] >= 'A' && buffer[i] <= 'Z'))
			{
				b = &buffer[i];
				for(j = 0; j < 16 - 1; j++)
				{
					if(b[j] >= 'A' && b[j] <= 'Z')
						name[j] = b[j] + 'a' - 'A';
					else if(b[j] >= 'a' && b[j] <= 'z')
						name[j] = b[j];
					else
						break;
				}
				name[j] = '\0';
				best = 0;
				k = 0;
				found = ~0;
				for(j = 0; j < MARSHAL_NAMED_COMPOUND_UNIT_COUNT; j++)
				{
					if(marshal_named_compound_units[j].name[0] == name[0])
					{
						for(k = 1; marshal_named_compound_units[j].name[k] == name[k] && name[k] != '\0'; k++);
						if(marshal_named_compound_units[j].name[k] == name[k])
						{
							found = marshal_named_compound_units[j].unit;
							break;
						}
						if(name[k] == '\0' && best < k)
						{
							best = k;
							found = marshal_named_compound_units[j].unit;
						}
					}
				}

				for(; name[k] != '\0'; k++);
				i += k - 1;
				if(found != ~0)
				{
					if(name[i] == '^')
					{
						i++;
						if(name[i] == '-')
						{
							power = -power;
							i++;
						}
						if(name[i] >= '0' && name[i] <= '4')
							power = (name[i++] - '0');
					}

					if(name[i] == 0xC2 && name[i + 1] == 0xB2)
					{
						power *= 2;
						i += 2;
					} 
					if(name[i] == 0xC2 && name[i + 1] == 0xB3)
					{
						power *= 3;
						i += 2;
					} 
					if(name[i] == 0xE2 && name[i + 1] == 0x81 && name[i + 1] == 0xB4)
					{
						power *= 4;
						i += 3;
					} 

					if(found == 0)
						found += 0;
				
					for(k = 0; k < MARSHAL_UBU_COUNT; k++)
						components[k] += (((found >> (k << 2)) & 15) - MARSHAL_UBUE_NOT_USED) * power;

					power = 1;
					k += 0;
				}
				else
					return 0;
			}else
				return 0;
		}
	}
	if(components[0] == 0 &&
		components[1] == 0 &&
		components[2] == 0 &&
		components[3] == 0 &&
		components[4] == 0 &&
		components[5] == 0 &&
		components[6] == 0)
		return 0;
	return marshal_units_si_derived_units_pack(components[0] + MARSHAL_UBUE_NOT_USED, 
													components[1] + MARSHAL_UBUE_NOT_USED,
													components[2] + MARSHAL_UBUE_NOT_USED,
													components[3] + MARSHAL_UBUE_NOT_USED,
													components[4] + MARSHAL_UBUE_NOT_USED,
													components[5] + MARSHAL_UBUE_NOT_USED,
													components[6] + MARSHAL_UBUE_NOT_USED);
}


#define MARSHAL_UNITS_DEFINED_ALLOCATION (1 << 16)
#define MARSHAL_UNITS_SI_ALLOCATION (8 * 8 * 8 * 8 * 8 * 8 * 8) /* & exponents */
#define MARSHAL_UNITS_CURRANCY_ALLOCATION (26 * 26 * 26) /* Three englich letters*/


#define MARSHAL_UNITS_SI_START MARSHAL_UNITS_DEFINED_ALLOCATION
#define MARSHAL_UNITS_CURRANCY_START (MARSHAL_UNITS_DEFINED_ALLOCATION + MARSHAL_UNITS_SI_ALLOCATION)

void marshal_units_currancy_to_text(uint32 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE])
{	
	unit -= MARSHAL_UNITS_CURRANCY_START;
	buffer[0] = 'A' + unit % 26;
	unit /= 26;
	buffer[1] = 'A' + unit % 26;
	unit /= 26;
	buffer[2] = 'A' + unit % 26;
	buffer[3] = '\0';
}


uint32 marshal_units_text_to_currancy(char *text)
{
	uint32 unit = MARSHAL_UNITS_CURRANCY_START, i, mult = 1;
	if(((text[0] >= 'A' && text[0] <= 'Z') || (text[0] >= 'a' && text[0] <= 'z')) &&
		((text[1] >= 'A' && text[1] <= 'Z') || (text[1] >= 'a' && text[1] <= 'z')) &&
		((text[2] >= 'A' && text[2] <= 'Z') || (text[2] >= 'a' && text[2] <= 'z')) &&
		text[3] == '\0')
	{
		for(i = 0; i < 3; i++)
		{
			if(text[i] > 'Z')
				unit += (text[i] - 'a') * mult;
			else
				unit += (text[i] - 'A') * mult;
			mult *= 26; 
		}
		return unit;
	}
	if(text[0] == '$' && text[1] == '\0') /* dollar sign */
		return MARSHAL_UNITS_CURRANCY_START + ('U' - 'A') +  26 * ('S' - 'A') +  26 * 26 * ('D' - 'A');
	i = 0;
	i = f_utf8_to_uint32(text, &i);	
	if(i == 0x00A3) /* pound */
		return MARSHAL_UNITS_CURRANCY_START + ('G' - 'A') +  26 * ('B' - 'A') +  26 * 26 * ('P' - 'A');
	if(i == 0x00A5) /* Yen */
		return MARSHAL_UNITS_CURRANCY_START + ('Y' - 'A') +  26 * ('E' - 'A') +  26 * 26 * ('N' - 'A');
	return 0;
}



char *marshal_units_members_defined_strings[/*MARSHAL_MEMBER_UNIT_DEFINED_COUNT*/] = {"", // MARSHAL_MEMBER_UNIT_NONE
																	"Date", // MARSHAL_MEMBER_UNIT_DATE
																	"Time", // MARSHAL_MEMBER_UNIT_TIME_OF_DAY
																	"Name", // MARSHAL_MEMBER_UNIT_NAME
																	"Subject", // MARSHAL_MEMBER_UNIT_SUBJECT
																	"Author", // MARSHAL_MEMBER_UNIT_AUTHOR
																	"Publisher", // MARSHAL_MEMBER_UNIT_PUBLISHER
																	"Source", // MARSHAL_MEMBER_UNIT_SOURCE
																	"Language", // MARSHAL_MEMBER_UNIT_LANUAGE
																	"Tags", // MARSHAL_MEMBER_UNIT_TAG
																	"Content", // MARSHAL_MEMBER_UNIT_CONTENT
																	"URL", // MARSHAL_MEMBER_UNIT_URL
																	"E-mail Address", // MARSHAL_MEMBER_UNIT_EMAIL_ADDRESS
																	"File path", // MARSHAL_MEMBER_UNIT_FILE_PATH
																	"Rating", // MARSHAL_MEMBER_UNIT_RATING
																	"Message", // MARSHAL_MEMBER_UNIT_MESSAGE_TEXT
																	"Matrix", // MARSHAL_MEMBER_UNIT_MATRIX
																	"Markdown", // MARSHAL_MEMBER_UNIT_MARKDOWN
																	"Image", // MARSHAL_MEMBER_UNIT_IMAGE
																	"RedRGBS", // MARSHAL_MEMBER_UNIT_RGBS_RED
																	"GreenRGBS", // MARSHAL_MEMBER_UNIT_RGBS_GREEN
																	"BlueRGBS", // MARSHAL_MEMBER_UNIT_RGBS_BLUE
																	"Alpha", // MARSHAL_MEMBER_UNIT_ALPHA
																	"RedACES", // MARSHAL_MEMBER_UNIT_RGBS_RED
																	"GreenACES", // MARSHAL_MEMBER_UNIT_RGBS_GREEN
																	"BlueACES", // MARSHAL_MEMBER_UNIT_RGBS_BLUE
																	"Sound Samples"}; // MARSHAL_MEMBER_UNIT_SOUND_SAMPLES

char *marshal_units_struct_defined_strings[/*MARSHAL_STRUCT_UNIT_DEFINED_COUNT*/] = {
																	"", // MARSHAL_STRUCT_UNIT_NONE
																	"Person", // MARSHAL_STRUCT_UNIT_PERSON
																	"Private Message", // MARSHAL_STRUCT_UNIT_PRIVATE_MESSAGE
																	"Public Message", // MARSHAL_STRUCT_UNIT_PUBLIC_MESSAGE
																	"Image", // MARSHAL_STRUCT_UNIT_IMAGE
																	"Phote", // MARSHAL_STRUCT_UNIT_PHOTO
																	"Sound", // MARSHAL_STRUCT_UNIT_SOUND
																	"Music", // MARSHAL_STRUCT_UNIT_MUSIC
																	"Video", // MARSHAL_STRUCT_UNIT_VIDEO
																	"Document", // MARSHAL_STRUCT_UNIT_DOCUMKENT
																	"Meta Data"}; // MARSHAL_STRUCT_UNIT_METADATA


uint32 marshal_units_text_to_defined(char *text, char **defines, uint define_count)
{
	uint i, j;
	if(text[0] == '\0')
		return 0;
	for(i = 0; text[i] != '\0' && (text[i] >= 'A' && text[i] <= 'Z') || (text[i] >= 'a' && text[i] <= 'z'); i++);
	if(text[i] != '\0')
		return 0;
	for(i = 1; i < define_count; i++)
	{
		for(j = 0; ; j++)
		{
			if(text[j] == '\0')
				return i;
			if(defines[i][j] == '\0')
				break;
			if(text[j] == '_')
			{
				if(defines[i][j] != ' ')
					break;
			}else if(text[j] > 'Z')
			{
				if(text[j] != defines[i][j] && text[j] - ('a' - 'A') != defines[i][j])
					break;
			}else
			{
				if(text[j] != defines[i][j] && text[j] + ('a' - 'A') != defines[i][j])
					break;
			}
		}
	}
	return 0;
}




char *marshal_units_member_unit_to_text_return(uint32 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE], boolean asci_only, boolean replace_white_space)
{
	if(unit == 0)
		return ""; // FIX ME
	if(unit < MARSHAL_MEMBER_UNIT_DEFINED_COUNT)
	{
		if(replace_white_space)
		{
			uint i;
			for(i = 0; marshal_units_members_defined_strings[unit][i] != '\0'; i++)
			{
				if(marshal_units_members_defined_strings[unit][i] <= ' ')
					buffer[i] = '_';
				else
					buffer[i] = marshal_units_members_defined_strings[unit][i];
			}
			buffer[i] = '\0';
			return buffer;
 		}
		return marshal_units_members_defined_strings[unit];
	}

	if(unit >= MARSHAL_UNITS_SI_START && unit < MARSHAL_UNITS_SI_START + MARSHAL_UNITS_SI_ALLOCATION)
	{
		marshal_units_si_derived_units_print(buffer, unit - MARSHAL_UNITS_SI_START, asci_only);
		return buffer;
	}
	if(unit >= MARSHAL_UNITS_CURRANCY_START && unit < MARSHAL_UNITS_CURRANCY_START + MARSHAL_UNITS_CURRANCY_ALLOCATION)
	{
		marshal_units_currancy_to_text(unit, buffer);
		return buffer;
	}
	return "";
}
boolean marshal_units_member_unit_to_text_buffer(uint32 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE], boolean asci_only)
{
	uint i;
	buffer[0] = '\0';
	if(unit == 0)
		return FALSE; // FIX ME
	if(unit < MARSHAL_MEMBER_UNIT_DEFINED_COUNT)
	{
		for(i = 0; marshal_units_members_defined_strings[unit][i] != 0; i++)
			buffer[i] = marshal_units_members_defined_strings[unit][i];
		buffer[i] = '\0';
	}
	if(unit >= MARSHAL_UNITS_SI_START && unit < MARSHAL_UNITS_SI_START + MARSHAL_UNITS_SI_ALLOCATION)
	{
		marshal_units_si_derived_units_print(buffer, unit - MARSHAL_UNITS_SI_START, asci_only);
		return TRUE;
	}
	if(unit >= MARSHAL_UNITS_CURRANCY_START && unit < MARSHAL_UNITS_CURRANCY_START + MARSHAL_UNITS_CURRANCY_ALLOCATION)
	{
		marshal_units_currancy_to_text(unit, buffer);
		return TRUE;
	}
	return FALSE;
}

uint32 marshal_units_member_text_to_unit(char *text)
{
	uint32 unit;
	if((unit = marshal_units_si_unit_parse(text)) != 0)
		return MARSHAL_UNITS_SI_START + unit;
	if(text[0] == '#')
		return MARSHAL_MEMBER_UNIT_TAG;
	if((unit = marshal_units_text_to_defined(text, marshal_units_members_defined_strings, MARSHAL_MEMBER_UNIT_DEFINED_COUNT)) != 0)
		return unit;
	if((unit = marshal_units_text_to_currancy(text)) != 0)
		return unit;
	return 0;
}

uint8 marshal_units_struct_text_to_unit(char *text)
{
	uint8 unit;
	if((unit = (uint8)marshal_units_text_to_defined(text, marshal_units_struct_defined_strings, MARSHAL_STRUCT_UNIT_DEFINED_COUNT)) != 0)
		return unit;
	return 0;
}



char *marshal_units_struct_unit_to_text_return(uint8 unit)
{
	if(unit < MARSHAL_STRUCT_UNIT_DEFINED_COUNT)
		return marshal_units_struct_defined_strings[unit];
	return "Unknown Unit";
}
boolean marshal_units_struct_unit_to_text_buffer(uint8 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE], boolean asci_only)
{
	char *invalid = "Unknown Unit";
	uint i;
	if(unit < MARSHAL_STRUCT_UNIT_DEFINED_COUNT)
	{
		for(i = 0; marshal_units_struct_defined_strings[unit][i] != 0; i++)
			buffer[i] = marshal_units_struct_defined_strings[unit][i];
		buffer[i] = '\0';
		return TRUE;
	}
	memcpy(buffer, invalid, 13);
	return FALSE;
}