/*
 * $Id: unistd_realpath.c,v 1.7 2006-01-08 12:04:27 obarthel Exp $
 *
 * :ts=4
 *
 * Portable ISO 'C' (1994) runtime library for the Amiga computer
 * Copyright (c) 2002-2015 by Olaf Barthel <obarthel (at) gmx.net>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *   - Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *
 *   - Neither the name of Olaf Barthel nor the names of contributors
 *     may be used to endorse or promote products derived from this
 *     software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef _STDLIB_NULL_POINTER_CHECK_H
#include "stdlib_null_pointer_check.h"
#endif /* _STDLIB_NULL_POINTER_CHECK_H */

/****************************************************************************/

#ifndef _UNISTD_HEADERS_H
#include "unistd_headers.h"
#endif /* _UNISTD_HEADERS_H */

/****************************************************************************/

/* The following is not part of the ISO 'C' (1994) standard. */

/****************************************************************************/

static struct Node *
allocate_path_part_node(const char * name)
{
	struct Node * path_part_node;
	size_t name_len;

	name_len = strlen(name);

	path_part_node = malloc(sizeof(*path_part_node) + name_len + 1);
	if (path_part_node != NULL)
	{
		path_part_node->ln_Name = (char *)&path_part_node[1];

		memcpy(path_part_node->ln_Name, name, name_len);
		path_part_node->ln_Name[name_len] = '\0';
	}

	return path_part_node;
}

/****************************************************************************/

char *
realpath(const char * path_name, char * buffer)
{
	#if defined(UNIX_PATH_SEMANTICS)
	struct name_translation_info path_name_nti;
	struct name_translation_info buffer_nti;
	#endif /* UNIX_PATH_SEMANTICS */

	BPTR lock = ZERO;
	char *result = NULL;

	BOOL buffer_allocated = FALSE;
	char *volume_name;
	int volume_name_len;
	struct List path_name_list;
	int path_name_len;
	int path_position;
	struct Node * path_part_node;
	D_S(struct FileInfoBlock,fib);
	BPTR parent_lock = ZERO;
	BPTR file_lock = ZERO;
	LONG status;

	ENTER();

	SHOWSTRING(path_name);
	SHOWPOINTER(buffer);

	assert( path_name != NULL && buffer != NULL );

	NewList(&path_name_list);

	if(__check_abort_enabled)
		__check_abort();

	#if defined(CHECK_FOR_NULL_POINTERS)
	{
		if (path_name == NULL || buffer == NULL)
		{
			SHOWSTRING("invalid parameters");

			__set_errno(EFAULT);
			goto out;
		}
	}
	#endif /* CHECK_FOR_NULL_POINTERS */

	#if defined(UNIX_PATH_SEMANTICS)
	{
		if (__unix_path_semantics)
		{
			if (path_name[0] == '\0')
			{
				SHOWMSG("no name given");

				__set_errno(ENOENT);
				goto out;
			}

			if (__translate_unix_to_amiga_path_name(&path_name, &path_name_nti) != 0)
				goto out;
		}
	}
	#endif /* UNIX_PATH_SEMANTICS */

	D(("trying to get a lock on '%s'",path_name));

	PROFILE_OFF();
	lock = Lock((STRPTR)path_name, SHARED_LOCK);
	PROFILE_ON();

	if (lock == ZERO)
	{
		D(("couldn't get a lock on %s", path_name));

		__set_errno(__translate_io_error_to_errno(IoErr()));
		goto out;
	}

	SHOWMSG("trying to obtain the absolute path");

	if (buffer != NULL)
	{
		PROFILE_OFF();
		status = NameFromLock(lock, buffer, PATH_MAX);
		PROFILE_ON();

		if (status == DOSFALSE)
		{
			SHOWMSG("NameFromLock() has failed");

			__set_errno(__translate_io_error_to_errno(IoErr()));
			goto out;
		}
	}
	else
	{
		/* Build the path from the Lock obtained on the file/directory,
		 * adding the name of each component to a list, moving up to
		 * the root directory.
		 */
		PROFILE_OFF();
		file_lock = DupLock(lock);
		PROFILE_ON();

		if (file_lock == ZERO)
		{
			__set_errno(__translate_io_error_to_errno(IoErr()));
			goto out;
		}

		while (TRUE)
		{
			SetIoErr(OK);

			/* Move on up: we stop once we are in the root directory. */
			PROFILE_OFF();
			parent_lock = ParentDir(file_lock);
			PROFILE_ON();

			if (parent_lock == ZERO)
			{
				/* Did we reach the root directory?
				 * Then all what's left to add is the
				 * volume name.
				 */
				if (IoErr() == OK)
					break;

				__set_errno(__translate_io_error_to_errno(IoErr()));
				goto out;
			}

			/* Get the name of this directory entry. */
			PROFILE_OFF();
			status = Examine(file_lock, fib);
			PROFILE_ON();

			if (status == FALSE)
			{
				__set_errno(__translate_io_error_to_errno(IoErr()));
				goto out;
			}

			/* Save the directory entry name for later. */
			path_part_node = allocate_path_part_node(fib->fib_FileName);
			if (path_part_node == NULL)
			{
				__set_errno(ENOMEM);
				goto out;
			}

			AddHead(&path_name_list, path_part_node);

			PROFILE_OFF();
			UnLock(file_lock);
			PROFILE_ON();

			/* Switch to the parent directory, then keep
			 * moving up the directory hierarchy.
			 */
			file_lock = parent_lock;
			parent_lock = ZERO;
		}

		if (IoErr() != OK)
		{
			__set_errno(__translate_io_error_to_errno(IoErr()));
			goto out;
		}

		/* The file lock has a reference to the volume which it is
		 * attached to. Pity that it's wrapped into BCPL data structures,
		 * and deeply nested ones, too. Time to buy a wider monitor
		 * again, I suppose :-(
		 */
		volume_name = BADDR(((struct DeviceList *)BADDR(((struct FileLock *)BADDR(lock))->fl_Volume))->dl_Name);

		/* Note: The volume name is a NUL-terminated BCPL string,
		 *       which means that the string length stored in the
		 *       first byte includes the NUL at the end of the
		 *       string. This is not a big deal, we just skip the
		 *       first byte, yielding a pretty normal NUL-terminated
		 *       'C' string.
		 */
		volume_name++;
		volume_name_len = strlen(volume_name);

		/* Now figure out how much memory needs to be allocated for
		 * the entire path, including the volume name.
		 */
		path_name_len = volume_name_len + 1;

		for (path_part_node = path_name_list.lh_Head ;
		     path_part_node->ln_Succ != NULL ;
		     path_part_node = path_part_node->ln_Succ)
		{
			path_name_len += strlen(path_part_node->ln_Name) + 1;
		}

		buffer = malloc(path_name_len);
		if (buffer == NULL)
		{
			__set_errno(ENOMEM);
			goto out;
		}

		/* We have enough memory to build the full path name. */
		buffer_allocated = TRUE;

		/* Start with the volume name. */
		path_position = 0;

		memcpy(&buffer[path_position], volume_name, volume_name_len);
		path_position += volume_name_len;

		buffer[path_position++] = ':';

		/* Then append all the directory names and perhaps
		 * a single file name at the end. The name list has been
		 * built in a manner which allows for each component
		 * to just get copied to the end of the full path
		 * string.
		 */
		for (path_part_node = path_name_list.lh_Head ;
		     path_part_node->ln_Succ != NULL ;
		     path_part_node = path_part_node->ln_Succ)
		{
			path_name_len = strlen(path_part_node->ln_Name);

			memcpy(&buffer[path_position], path_part_node->ln_Name, path_name_len);
			path_position += path_name_len;

			/* If this is the final part of the path name,
			 * stop and do not add a '/' character to the
			 * path string.
			 */
			if (path_part_node == path_name_list.lh_TailPred)
				break;

			buffer[path_position++] = '/';
		}

		/* That's all, folks. */
		buffer[path_position] = '\0';
	}

	#if defined(UNIX_PATH_SEMANTICS)
	{
		if (__unix_path_semantics)
		{
			if (__translate_amiga_to_unix_path_name((char const **)&buffer, &buffer_nti) != 0)
				goto out;

			__restore_path_name((char const **)&buffer, &buffer_nti);

			strcpy(buffer, buffer_nti.substitute);
		}
	}
	#endif /* UNIX_PATH_SEMANTICS */

	result = buffer;

	SHOWSTRING(buffer);

 out:
 
	/* Clean up if something went wrong... */
	if (result == NULL && buffer_allocated)
		free(buffer);

	while((path_part_node = RemHead(&path_name_list)) != NULL)
		free(path_part_node);

	PROFILE_OFF();

	UnLock(file_lock);
	UnLock(parent_lock);

	UnLock(lock);

	PROFILE_ON();

	RETURN(result);
	return(result);
}
