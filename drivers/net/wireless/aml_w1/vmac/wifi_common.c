/*
 ****************************************************************************************
 *
 * Copyright (C) Amlogic 2020-2024
 *
 * Project: file read write
 *
 * Description:
 *     file read write fun
 *
 *
 ****************************************************************************************
 */
#include "wifi_hal_com.h"
#include <linux/namei.h>
#include "wifi_common.h"

#include <linux/module.h>
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 15, 0))
MODULE_IMPORT_NS("VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver");
#endif

/*
* Test if the specific @param path is a regular file and readable.
* If readable and @param sz is given, the file size is stored there.
* @param path the path of the file to test
* @return 0 on success, or a negative Linux error code
*/
int isFileReadable(const char *path, u32 *sz)
{
    struct file *fp;
    loff_t pos = 0;
    ssize_t rlen;
    char buf;
    int ret = 0;

    fp = filp_open(path, O_RDONLY, 0);
    if (IS_ERR(fp))
        return PTR_ERR(fp);

    if (!S_ISREG(file_inode(fp)->i_mode)) {
        ret = -EINVAL;
    } else {
        rlen = kernel_read(fp, &buf, 1, &pos);
        if (rlen != 1)
            ret = rlen < 0 ? rlen : -ENODATA;
    }

    if (ret == 0 && sz)
        *sz = i_size_read(file_inode(fp));

    filp_close(fp, NULL);
    return ret;
}

/*
* Open the file with @param path and read at most @param sz bytes into @param buf
* @return the number of bytes read, or a negative Linux error code
*/
static int retriveFromFile(const char *path, u8 *buf, u32 sz)
{
    struct file *fp;
    loff_t pos = 0;
    u32 sum = 0;
    ssize_t rlen;
    int ret = 0;

    if (!path || !buf)
        return -EINVAL;

    fp = filp_open(path, O_RDONLY, 0);
    if (IS_ERR(fp))
        return PTR_ERR(fp);

    while (sum < sz) {
        rlen = kernel_read(fp, buf + sum, sz - sum, &pos);
        if (rlen < 0) {
            ret = rlen;
            break;
        }
        if (rlen == 0)
            break;
        sum += rlen;
    }

    filp_close(fp, NULL);
    return ret < 0 ? ret : (int)sum;
}

/*
* Open (creating if needed) the file with @param path and write @param sz bytes
* from @param buf into it
* @return the number of bytes written, or a negative Linux error code
*/
static int storeToFile(const char *path, u8 *buf, u32 sz)
{
    struct file *fp;
    loff_t pos = 0;
    u32 sum = 0;
    ssize_t wlen;
    int ret = 0;

    if (!path || !buf)
        return -EINVAL;

    fp = filp_open(path, O_CREAT | O_WRONLY, 0666);
    if (IS_ERR(fp))
        return PTR_ERR(fp);

    while (sum < sz) {
        wlen = kernel_write(fp, buf + sum, sz - sum, &pos);
        if (wlen < 0) {
            ret = wlen;
            break;
        }
        if (wlen == 0)
            break;
        sum += wlen;
    }

    filp_close(fp, NULL);
    return ret < 0 ? ret : (int)sum;
}

/*
* Test if the specific @param path is a file and readable
* @param path the path of the file to test
* @return true or false
*/
int aml_is_file_readable(const char *path)
{
    if (isFileReadable(path, NULL) == 0) {
        return true;
    } else {
        return false;
    }
}

/*
* Test if the specific @param path is a file and readable.
* If readable, @param sz is got
* @param path the path of the file to test
* @return _TRUE or _FALSE
*/
int aml_is_file_readable_with_size(const char *path, u32 *sz)
{
    if (isFileReadable(path, sz) == 0) {
        return true;
    } else {
        return false;
    }
}

/*
* Test if the specific @param path is a readable file with valid size.
* If readable, @param sz is got
* @param path the path of the file to test
* @return _TRUE or _FALSE
*/
int aml_readable_file_sz_chk(const char *path, u32 sz)
{
    u32 fsz;

    if (aml_is_file_readable_with_size(path, &fsz) == false) {
        return false;
    }

    if (fsz > sz) {
        return false;
    }

    return true;
}

/*
* Open the file with @param path and retrive the file content into memory starting from @param buf for @param sz at most
* @param path the path of the file to open and read
* @param buf the starting address of the buffer to store file content
* @param sz how many bytes to read at most
* @return the byte we've read
*/
int aml_retrieve_from_file(const char *path, u8 *buf, u32 sz)
{
    int ret = retriveFromFile(path, buf, sz);
    return ret >= 0 ? ret : 0;
}

/*
* Open the file with @param path and write @param sz byte of data starting from @param buf into the file
* @param path the path of the file to open and write
* @param buf the starting address of the data to write into file
* @param sz how many bytes to write at most
* @return the byte we've written
*/
int aml_store_to_file(const char *path, u8 *buf, u32 sz)
{
    int ret = storeToFile(path, buf, sz);
    return ret >= 0 ? ret : 0;
}

/**
* IsHexDigit -
*
* Return TRUE if chTmp is represent for hex digit
* FALSE otherwise.
*/
bool aml_char_is_hex_digit(char chTmp)
{
    if ((chTmp >= '0' && chTmp <= '9') ||
        (chTmp >= 'a' && chTmp <= 'f') ||
        (chTmp >= 'A' && chTmp <= 'F')) {
        return true;
    } else {
        return false;
    }
}


u32 aml_read_macaddr_from_file(const char *path, u8 *buf)
{
    u32 i;
    u8 temp[3];
    u32 ret = false;

    u8 file_data[FILE_DATA_LEN];
    u32 read_size;
    u8 addr[ETH_ALEN];

    read_size = aml_retrieve_from_file(path, file_data, FILE_DATA_LEN);
    if (read_size != FILE_DATA_LEN) {
        pr_err("%s read from %s fail\n", __func__, path);
        goto exit;
    }

    temp[2] = 0; /* end of string '\0' */

    for (i = 0 ; i < ETH_ALEN ; i++) {
        if (aml_char_is_hex_digit(file_data[PARSE_DIGIT_BASE + i * 3]) == false
            || aml_char_is_hex_digit(file_data[PARSE_DIGIT_BASE + i * 3 + 1]) == false) {
            pr_err("%s invalid 8-bit hex format for address offset:%u\n", __func__, i);
            goto exit;
        }

        if (i < ETH_ALEN - 1 && file_data[PARSE_DIGIT_BASE + i * 3 + 2] != ':') {
            pr_err("%s invalid separator after address offset:%u\n", __func__, i);
            goto exit;
        }

        temp[0] = file_data[PARSE_DIGIT_BASE + i * 3];
        temp[1] = file_data[PARSE_DIGIT_BASE + i * 3 + 1];
        if (sscanf(temp, "%hhx", &addr[i]) != 1) {
            pr_err("%s sscanf fail for address offset:0x%03x\n", __func__, i);
            goto exit;
        }
    }
    memset(buf, '\0', ETH_ALEN);
    memcpy(buf, addr, ETH_ALEN);

    ret = true;

exit:
    return ret;
}
