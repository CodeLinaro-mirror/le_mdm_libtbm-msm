AM_CFLAGS = \
	@LIBTBM_MSM_CFLAGS@ \
	-I$(top_srcdir) \
	-I$(top_srcdir)/src

libtbm_msm_la_LTLIBRARIES = libtbm_msm.la
libtbm_msm_ladir = ${bufmgr_dir}
libtbm_msm_la_LIBADD = @LIBTBM_MSM_LIBS@
libtbm_msm_la_LDFLAGS = -module -avoid-version
libtbm_msm_la_SOURCES = \
	tbm_bufmgr_msm8x30.c
