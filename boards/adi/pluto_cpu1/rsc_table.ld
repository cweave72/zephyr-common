/* SPDX-License-Identifier: Apache-2.0 */

/* Linux remoteproc reads the section with the name ".resource_table". */
SECTION_PROLOGUE(.resource_table,,)
{
	KEEP(*(.resource_table))
} GROUP_DATA_LINK_IN(RAMABLE_REGION, RAMABLE_REGION)
