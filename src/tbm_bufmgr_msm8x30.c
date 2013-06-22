/**************************************************************************
 * tbm_bufmgr_msm8x30.c
 *
 * Copyright (c) 2009, 2013 The Linux Foundation. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above copyright
 *       notice, this list of conditions and the following disclaimer in the
 *       documentation and/or other materials provided with the distribution.
 *     * Neither the name of The Linux Foundation nor
 *       the names of its contributors may be used to endorse or promote
 *       products derived from this software without specific prior written
 *       permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NON-INFRINGEMENT ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
 * OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
 * OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF
 * ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */


#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>

#include <tbm_bufmgr.h>
#include <tbm_bufmgr_backend.h>
#include <xf86drm.h>

#include <drm/kgsl_drm.h>

#define ALIGN(_v, _d) (((_v) + ((_d) - 1)) & ~((_d) - 1))
#define DEBUG

#ifdef DEBUG
static int bDebug = 1;
#define DBG(...) if(bDebug&0x1) fprintf(stderr, __VA_ARGS__)
#else
#define DBG(...)
#endif

/* check condition */
#define MSM8X30_RETURN_IF_FAIL(cond) {\
    if (!(cond)) {\
        fprintf (stderr, "[%s] : '%s' failed.\n", __FUNCTION__, #cond);\
        return;\
    }\
}
#define MSM8X30_RETURN_VAL_IF_FAIL(cond, val) {\
    if (!(cond)) {\
        fprintf (stderr, "[%s] : '%s' failed.\n", __FUNCTION__, #cond);\
        return val;\
    }\
}


#define MSM_DRM_MEMTYPE_EBI          0
#define MSM_DRM_MEMTYPE_SMI          1
#define MSM_DRM_MEMTYPE_KMEM         2
#define MSM_DRM_MEMTYPE_KMEM_NOCACHE 3

typedef struct _tbm_bo_msm
{
    int fd;						/*!< DRM file descriptor for the buffer object */
    int ion_fd;
    unsigned int name;			/*!< DRM buffer name for shared objects */
    int memtype;
    unsigned int size;			/*!< Size of the buffer */
    unsigned int handle;			/*!< Local handle for the buffer */
    int count;					/*!< Number of sub buffers in the object */
    void *hostptr;				/*!< Mapped CPU address for the buffer object */
    void *virtaddr[3];
    unsigned int offsets[3];		 /*!< Array of offsets for the sub buffers */
    unsigned int gpuaddr[3];		/*!< Mapped GPU address for the buffer object */
    int ref;
    int active;					/*!< Currently active sub-buffer in the object */
    unsigned long long offset;	/*!< Mmap() offset for the object */
    int gpu_mapped;                    /*!< Flag if the current bo was mapped */
}tbm_bo_msm;

typedef struct _tbm_bufmgr_msm
{
    int isLocal;
    int fd;

    void* hashBos;
}tbm_bufmgr_msm;

char* STR_DEVICE[]=
{
    "DEF",
    "CPU",
    "2D",
    "3D",
    "MM"
};

static int
msm_drm_bo_set_memtype(tbm_bo_msm *bo_msm)
{
    int ret;
    struct drm_kgsl_gem_memtype mtype;

    if (bo_msm == NULL || bo_msm->handle == 0)
	return -1;

    /* Only fail the ioctl() once - the other times just quietly
     * force the mode to EBI - see below */

    memset(&mtype, 0, sizeof(mtype));
    mtype.handle = bo_msm->handle;
    mtype.type = bo_msm->memtype;

    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_SETMEMTYPE, &mtype);
    if (ret < 0) {
	/* If the ioctl() isn't supported, then the legacy behavior
	 * is to put everything is in EBI */

	if (errno == EINVAL) {
	    DBG("DRM:  DRM_IOCTL_KGSL_GEM_SETMEMTYPE is not supported.\n");
	    DBG("      All offscreen memory will be in EBI\n");

	    bo_msm->memtype = DRM_KGSL_GEM_TYPE_EBI;

            /* Set a flag so we don't come in here and fail for every
	     * allocation */
	    return 0;
	}
    }

    return ret;
}

static int
tbm_msm8x30_funcs_bo_size(tbm_bo bo)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, 0);

    tbm_bo_msm *bo_msm;

    bo_msm = (tbm_bo_msm *)tbm_backend_get_bo_priv(bo);

    return bo_msm->size;
}

static void
_tbm_bo_free(tbm_bo_msm *bo_msm)
{
    struct drm_gem_close gemclose;
    int ret=0;
    int i=0;

    if (bo_msm == NULL || bo_msm->handle == 0)
	    return;

    if (bo_msm->hostptr)
    {
        munmap((void *) bo_msm->hostptr, bo_msm->size * bo_msm->count);
        bo_msm->hostptr = NULL;

        for(i = 0; i < bo_msm->count; i++)
            bo_msm->virtaddr[i] = NULL;
    }

    if(bo_msm->gpu_mapped == 1)
    {
        struct drm_kgsl_gem_bind_gpu bind;

        bind.handle = bo_msm->handle;
        ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_UNBIND_GPU, &bind);
        if (ret < 0)
        {
            DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_KGSL_GEM_UNBIND_GPU failed\n", getpid(), __FUNCTION__, __LINE__);
            DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        }

        for(i = 0; i < bo_msm->count; i++)
            bo_msm->gpuaddr[i] = 0;
        bo_msm->gpu_mapped = 0;
    }

    if (bo_msm->ion_fd > 0)
    {
        close(bo_msm->ion_fd);
        bo_msm->ion_fd = 0;
    }

    memset(&gemclose, 0, sizeof(gemclose));
    gemclose.handle = bo_msm->handle;
    ret = ioctl(bo_msm->fd, DRM_IOCTL_GEM_CLOSE, &gemclose);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_GEM_CLOSE failed\n", getpid(), __FUNCTION__, __LINE__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
    }

    free(bo_msm);
}

static void
tbm_msm8x30_funcs_bo_free(tbm_bo bo)
{
    tbm_bo_msm *bo_msm;

    if(!bo)
        return;

    bo_msm = (tbm_bo_msm *)tbm_backend_get_bo_priv(bo);
    MSM8X30_RETURN_IF_FAIL (bo_msm!=NULL);

    _tbm_bo_free(bo_msm);

    return;
}

/*!
 * \brief Allocate the memory associated with the buffer object
 * \param bo the buffer object to allocate
 * \return 0 on success or -1 on failure
 */
static void *
tbm_msm8x30_funcs_bo_alloc(tbm_bo bo, int size, int flags)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, 0);

    struct drm_kgsl_gem_create create;
    struct drm_kgsl_gem_alloc alloc;
    struct drm_kgsl_gem_get_ion_fd ionfdioctl;
    tbm_bo_msm *bo_msm;
    tbm_bufmgr_msm *bufmgr_msm;

    int ret;

    size = (size + (getpagesize() - 1)) & ~(getpagesize() - 1);
    if( size == 0 )
        return NULL;
   
    size = ALIGN(size,32);

    bufmgr_msm = (tbm_bufmgr_msm *)tbm_backend_get_bufmgr_priv(bo);
    MSM8X30_RETURN_VAL_IF_FAIL (bufmgr_msm!=NULL, 0);

    if (bufmgr_msm->fd == 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d drm fd is not exist\n", getpid(), __FUNCTION__, __LINE__);
        return NULL;
    }

    memset(&create, 0, sizeof(create));
    create.size = size;

    ret = ioctl(bufmgr_msm->fd, DRM_IOCTL_KGSL_GEM_CREATE, &create);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_KGSL_GEM_CREATE failed\n", getpid(), __FUNCTION__, __LINE__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        return NULL;
    }

    bo_msm = calloc(1, sizeof(tbm_bo_msm));
    if(bo_msm == NULL)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d tbm_bo_msm alloc failed\n", getpid(), __FUNCTION__, __LINE__);
        return NULL;
    }

    bo_msm->size = size;
    bo_msm->handle = create.handle;
    bo_msm->fd = bufmgr_msm->fd;
    bo_msm->active = 0;
    bo_msm->count = 1;
    bo_msm->memtype = DRM_KGSL_GEM_TYPE_KMEM;
    bo_msm->gpu_mapped = 0;
    msm_drm_bo_set_memtype(bo_msm);

    memset(&alloc, 0, sizeof(alloc));
    alloc.handle = bo_msm->handle;

    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_ALLOC, &alloc);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] %s  failed to DRM_IOCTL_KGSL_GEM_ALLOC\n", getpid(), __FUNCTION__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        free (bo_msm);
        return NULL;
    }

    bo_msm->offset = alloc.offset;
    ionfdioctl.handle = bo_msm->handle;

    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_GET_ION_FD, &ionfdioctl);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] %s  failed to DRM_IOCTL_KGSL_GEM_GET_ION_FD\n", getpid(), __FUNCTION__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        free (bo_msm);
		return NULL;
    }

    bo_msm->ion_fd = ionfdioctl.ion_fd;

    DBG("[libtbm-msm8x30:%d] %s  Success!!\n", getpid(), __FUNCTION__);

    return (void *)bo_msm;
}

/*!
 * \brief Import to a DRM buffer name and create a local handle
 * \param fd File descriptor for the DRM device
 * \param name The DRM buffer name to attach to
 * \return A pointer to the local buffer object structure or NULL on error
 */
static void *
tbm_msm8x30_funcs_bo_import(tbm_bo bo, unsigned int key)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, 0);

    struct drm_gem_open open;
    struct drm_kgsl_gem_get_ion_fd ionfdioctl;
    tbm_bo_msm *bo_msm;
    tbm_bufmgr_msm *bufmgr_msm;
    struct drm_kgsl_gem_alloc alloc;
    int ret;

    bufmgr_msm = (tbm_bufmgr_msm *)tbm_backend_get_bufmgr_priv(bo);
    MSM8X30_RETURN_VAL_IF_FAIL (bufmgr_msm!=NULL, 0);

    if (bufmgr_msm->fd == 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d drm fd is not exist\n", getpid(), __FUNCTION__, __LINE__);
        return NULL;
    }

    bo_msm = calloc(1, sizeof(tbm_bo_msm));
    if (bo_msm == NULL)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d tbm_bo_msm alloc failed\n", getpid(), __FUNCTION__, __LINE__);
        return NULL;
    }

    memset(&open, 0, sizeof(open));
    open.name = key;

    ret = ioctl(bufmgr_msm->fd, DRM_IOCTL_GEM_OPEN, &open);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_GEM_OPEN failed\n", getpid(), __FUNCTION__, __LINE__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        free (bo_msm);
        return NULL;
    }

    bo_msm->size = open.size;
    bo_msm->handle = open.handle;
    bo_msm->fd = bufmgr_msm->fd;
    bo_msm->name = key;

    bo_msm->count = -1;
    bo_msm->gpu_mapped = 0;	

    memset(&alloc, 0, sizeof(alloc));
    alloc.handle = bo_msm->handle;

    // TODO: Do I need to this function??
    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_ALLOC, &alloc);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] %s  failed to DRM_IOCTL_KGSL_GEM_ALLOC\n", getpid(), __FUNCTION__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        return NULL;
    }

    bo_msm->offset = alloc.offset;

    ionfdioctl.handle = bo_msm->handle;
    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_GET_ION_FD, &ionfdioctl);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_KGSL_GEM_GET_ION_FD failed\n", getpid(), __FUNCTION__, __LINE__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        free (bo_msm);
        return NULL;
    }
    bo_msm->ion_fd = ionfdioctl.ion_fd;

    DBG("[libtbm-msm8x30:%d][%s] buffer->name=%d is imported!\n", getpid(), __FUNCTION__, key);
    return (void *)bo_msm;
}

static unsigned int
tbm_msm8x30_funcs_bo_export(tbm_bo bo)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, 0);

    tbm_bo_msm *bo_msm;
    struct drm_gem_flink flink;
    int ret;

    bo_msm = (tbm_bo_msm *)tbm_backend_get_bo_priv(bo);
    MSM8X30_RETURN_VAL_IF_FAIL (bo_msm!=NULL, 0);

    if( bo_msm->name == 0 )
    {
        memset(&flink, 0, sizeof(flink));

        flink.handle = bo_msm->handle;
        ret = ioctl(bo_msm->fd, DRM_IOCTL_GEM_FLINK, &flink);
        if (ret < 0)
        {
            DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_GEM_FLINK failed\n", getpid(), __FUNCTION__, __LINE__);
            DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
            return -1;
        }

        bo_msm->name = flink.name;
    }

    return (unsigned int)bo_msm->name;
}

static int tbm_msm8x30_funcs_bo_map_cpu(tbm_bo_msm *bo_msm)
{
    int i = 0;
    int ret = 0;
    unsigned int mapsize = 0;

    mapsize = bo_msm->size;
    bo_msm->offsets[0] = 0;

#ifdef DRM_IOCTL_KGSL_GEM_GET_BUFINFO
    {
	struct drm_kgsl_gem_bufinfo bufinfo;
	bufinfo.handle = bo_msm->handle;

	ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_GET_BUFINFO, &bufinfo);

	if (ret == 0) {
	    for(i = 0; i < bufinfo.count; i++) {
		bo_msm->offsets[i] = bufinfo.offset[i];
		bo_msm->gpuaddr[i] = bufinfo.gpuaddr[i];
	    }

	    bo_msm->count = bufinfo.count;
	    bo_msm->active = bufinfo.active;

	    mapsize = bo_msm->size * bo_msm->count;
	}
    }
    DBG("[libtbm-msm8x30:%d] %s:%d buffer->name=%d count=%d active=%d\n", getpid(), __FUNCTION__, __LINE__, bo_msm->name, bo_msm->count, bo_msm->active);
#endif

    /* Already mapped */
    if (bo_msm->hostptr != NULL)
    {
        DBG("[libtbm-msm8x30:%d] %s:%d bo_msm->hostptr is already mapped\n", getpid(), __FUNCTION__, __LINE__);
        return 0;
    }

    if (!bo_msm->ion_fd) {
	if (ret)
	{
		DBG("[libtbm-msm8x30:%d] error %s:%d DRM:  Unable to allocate: bo_msm->ion_fd is NULL\n", getpid(), __FUNCTION__, __LINE__);
		return ret;
	}
    }

    if (ret == 0)
    {
        bo_msm->hostptr = mmap(0, mapsize, PROT_READ | PROT_WRITE, MAP_SHARED, bo_msm->ion_fd, 0);
    }
    else
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM: DRM_IOCTL_KGSL_GEM_GET_BUFINFO failed:%m\n", getpid(), __FUNCTION__, __LINE__);
        return -1;
    }

    if (bo_msm->hostptr == MAP_FAILED) {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM:  Unable to map: %m\n", getpid(), __FUNCTION__, __LINE__);
        return -1;
    }

    for(i = 0; i < bo_msm->count; i++)
	bo_msm->virtaddr[i] = (void *) bo_msm->hostptr + bo_msm->offsets[i];

    return ret;
}

static int tbm_msm8x30_funcs_bo_map_gpu(tbm_bo_msm *bo_msm)
{
    struct drm_kgsl_gem_bind_gpu bind;
    int ret,i;

    if (bo_msm == NULL)
        return -1;

    if (bo_msm->gpuaddr[0])
    {
        DBG("[libtbm-msm8x30:%d] %s:%d bo_msm->gpuaddr is already mapped\n", getpid(), __FUNCTION__, __LINE__);
        return 1;
	}

    if (bo_msm->gpu_mapped && bo_msm->gpuaddr[0])
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d bo_msm->gpu_mapped is true and bo_msm->gpuaddr is not null\n", getpid(), __FUNCTION__, __LINE__);
        return 1;
    }

    bind.handle = bo_msm->handle;

    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_BIND_GPU, &bind);
    if (ret < 0)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_KGSL_GEM_BIND_GPU\n", getpid(), __FUNCTION__, __LINE__);
        DBG("[libtbm-msm8x30:%d] %s  Reason : %s\n", getpid(), __FUNCTION__, strerror(errno));
        return -1;
    }
    bo_msm->gpu_mapped = 1;

    struct drm_kgsl_gem_bufinfo bufinfo;
    bufinfo.handle = bo_msm->handle;
    ret = ioctl(bo_msm->fd, DRM_IOCTL_KGSL_GEM_GET_BUFINFO, &bufinfo);
    if(ret)
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d DRM_IOCTL_KGSL_GEM_GET_BUFINFO\n", getpid(), __FUNCTION__, __LINE__);
        return -1;
    }

    for (i = 0; i < bufinfo.count; i++) {
        bo_msm->gpuaddr[i] = bufinfo.gpuaddr[i];
        bo_msm->offsets[i] = bufinfo.offset[i];
    }

    bo_msm->count = bufinfo.count;
    bo_msm->active = bufinfo.active;

    return 1;
}

/**
 *  In KGSL-DRM,
 *      TBM_DEVICE_DEFAULT      : return gem handle
 *      TBM_DEVICE_CPU             : return virtual address
 *      TBM_DEVICE_2D               : return ion_fd
 *      TBM_DEVICE_3D               : return gpu address. ( This is physical address )
 */
static tbm_bo_handle
tbm_msm8x30_funcs_bo_map(tbm_bo bo, int device, int opt)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, (tbm_bo_handle) NULL);

    tbm_bo_msm *bo_msm;
    tbm_bo_handle ret;

    bo_msm = (tbm_bo_msm *)tbm_backend_get_bo_priv(bo);
    MSM8X30_RETURN_VAL_IF_FAIL (bo_msm!=NULL, (tbm_bo_handle) NULL);

    if( device == TBM_DEVICE_CPU )
    {
        tbm_msm8x30_funcs_bo_map_cpu(bo_msm);
        // FIXME: need to verify bo_msm->active!!
	 ret.ptr = bo_msm->virtaddr[bo_msm->active];;
    }
    else if( device == TBM_DEVICE_3D )
    {
        tbm_msm8x30_funcs_bo_map_gpu(bo_msm);
        // FIXME: need to verify bo_msm->active!!
        ret.u32 = (uint32_t)bo_msm->gpuaddr[bo_msm->active];
    }
    else if( device == TBM_DEVICE_2D )
    {
        ret.s32 = (uint32_t)bo_msm->ion_fd;
    }
    else if( device == TBM_DEVICE_DEFAULT )
    {
        ret.u32 = (uint32_t)bo_msm->handle;
    }
    else
    {
        DBG("[libtbm-msm8x30:%d] error %s:%d Device(%s) is not supported in tbm_msm\n", getpid(), __FUNCTION__, __LINE__, STR_DEVICE[device]);
        return (tbm_bo_handle) NULL;
    }

    DBG("[libtbm-msm8x30:%d] %s:%d device_type=%d bo_msm->count=%d active=%d\n", getpid(), __FUNCTION__, __LINE__, device, bo_msm->count, bo_msm->active);
    return ret;
}

static tbm_bo_handle
tbm_msm8x30_funcs_bo_get_handle(tbm_bo bo, int device)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, (tbm_bo_handle) NULL);

    tbm_bo_handle ret=(tbm_bo_handle)NULL;

    ret = tbm_msm8x30_funcs_bo_map(bo, device, 0);

    return ret;
}

static int
tbm_msm8x30_funcs_bo_unmap(tbm_bo bo)
{
    /* To be implemented .. */
    return 1;
}

static int
tbm_msm8x30_funcs_bo_get_global_key(tbm_bo bo)
{
    MSM8X30_RETURN_VAL_IF_FAIL (bo!=NULL, 0);

    tbm_bo_msm *bo_msm;

    bo_msm = (tbm_bo_msm *)tbm_backend_get_bo_priv(bo);
    MSM8X30_RETURN_VAL_IF_FAIL (bo_msm!=NULL, 0);

    if (!bo_msm->name)
    {
        if (!bo_msm->fd)
            return -1;

        bo_msm->name = tbm_msm8x30_funcs_bo_export(bo);
    }

    return bo_msm->name;
}

static int
tbm_msm8x30_bo_lock(tbm_bo bo)
{
	// TODO: It will be implemented by genlock.
	return 1;
}

static int
tbm_msm8x30_bo_unlock(tbm_bo bo)
{
	// TODO: It will be implemented by genlock.
	return 1;
}

static void
tbm_msm8x30_funcs_bufmgr_deinit(void *priv)
{
    MSM8X30_RETURN_IF_FAIL (priv!=NULL);

    tbm_bufmgr_msm *bufmgr_msm = (tbm_bufmgr_msm *)priv;

    if(bufmgr_msm->hashBos)
    {
        unsigned long key;
        void *value;

        while(0 < drmHashFirst(bufmgr_msm->hashBos, &key, &value))
        {
            free(value);
            drmHashDelete(bufmgr_msm->hashBos, key);
        }

        drmHashDestroy(bufmgr_msm->hashBos);
    }

    free(bufmgr_msm);
}


MODULEINITPPROTO (init_tbm_bufmgr_priv);

static TBMModuleVersionInfo MSM8x30VersRec =
{
    "MSM8x30",
    "Samsung",
    TBM_ABI_VERSION,
};

TBMModuleData tbmModuleData = { &MSM8x30VersRec, init_tbm_bufmgr_priv};

int
init_tbm_bufmgr_priv(tbm_bufmgr bufmgr, int fd)
{
    tbm_bufmgr_msm *bufmgr_msm;
    tbm_bufmgr_backend bufmgr_backend;

    if(!bufmgr)
        return 0;

    bufmgr_msm = calloc(1, sizeof(tbm_bufmgr_msm));
    if(!bufmgr_msm)
    {
        DBG("[libtbm-msm8x30:%d] error: Fail to alloc bufmgr_msm!\n", getpid());
        return 0;
    }

    //Create Hash Table
    bufmgr_msm->hashBos = drmHashCreate();

    bufmgr_msm->fd = fd;

    bufmgr_backend = tbm_backend_alloc();
    if (!bufmgr_backend)
    {
        fprintf (stderr, "[libtbm-msm:%d] error: Fail to create drm!\n", getpid());
        free (bufmgr_msm);
        return 0;
    }

    bufmgr_backend->flags = TBM_CACHE_CTRL_BACKEND|TBM_LOCK_CTRL_BACKEND;

    bufmgr_backend->priv = (void *)bufmgr_msm;
    bufmgr_backend->bufmgr_deinit = tbm_msm8x30_funcs_bufmgr_deinit,
    bufmgr_backend->bo_size = tbm_msm8x30_funcs_bo_size,
    bufmgr_backend->bo_alloc = tbm_msm8x30_funcs_bo_alloc,
    bufmgr_backend->bo_free = tbm_msm8x30_funcs_bo_free,
    bufmgr_backend->bo_import = tbm_msm8x30_funcs_bo_import,
    bufmgr_backend->bo_export = tbm_msm8x30_funcs_bo_export,
    bufmgr_backend->bo_get_handle = tbm_msm8x30_funcs_bo_get_handle,
    bufmgr_backend->bo_map = tbm_msm8x30_funcs_bo_map,
    bufmgr_backend->bo_unmap = tbm_msm8x30_funcs_bo_unmap,
    bufmgr_backend->bo_cache_flush = NULL,
    bufmgr_backend->bo_get_global_key = tbm_msm8x30_funcs_bo_get_global_key,
    bufmgr_backend->bo_lock = tbm_msm8x30_bo_lock;
    bufmgr_backend->bo_unlock = tbm_msm8x30_bo_unlock;
    
    if (!tbm_backend_init (bufmgr, bufmgr_backend))
    {
        fprintf (stderr, "[libtbm-msm:%d] error: Fail to init backend!\n", getpid());
        tbm_backend_free (bufmgr_backend);
        free (bufmgr_msm);
        return 0;
    }

#ifdef DEBUG
    {
        char* env;
        env = getenv("TBM_MSM8x30_DEBUG");
        if(env)
        {
            bDebug = atoi(env);
            fprintf(stderr, "TBM_MSM8x30_DEBUG=%s\n", env);
        }
        else
        {
            bDebug = 0;
        }
    }
#endif

    DBG("[libtbm-msm8x30:%d] %s fd:%d\n", getpid(), __FUNCTION__, fd);

    return 1;
}

