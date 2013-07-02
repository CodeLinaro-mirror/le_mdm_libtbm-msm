
AC_PREREQ(2.60)

AC_INIT([libtbm-msm],
	1.0.0,
	[],
	libtbm-msm)

AC_USE_SYSTEM_EXTENSIONS
AC_CONFIG_SRCDIR([Makefile.am])
AM_CONFIG_HEADER([config.h])
AC_CONFIG_MACRO_DIR([m4])

AM_INIT_AUTOMAKE([dist-bzip2])

AM_MAINTAINER_MODE

AC_DISABLE_STATIC
AC_PROG_LIBTOOL
AC_PROG_CC

AC_HEADER_STDC
AC_SYS_LARGEFILE
AC_FUNC_ALLOCA

PKG_CHECK_MODULES(LIBTBM, [libtbm])
PKG_CHECK_MODULES(LIBDRM, libdrm)

LIBTBM_MSM_CFLAGS="$LIBDRM_CFLAGS $LIBTBM_CFLAGS "
LIBTBM_MSM_LIBS="$LIBDRM_LIBS $LIBTBM_LIBS "
AC_SUBST(LIBTBM_MSM_CFLAGS)
AC_SUBST(LIBTBM_MSM_LIBS)

AC_ARG_WITH(kernel-headers,
	    AC_HELP_STRING([--with-kernel-headers=DIR],
			   [Kernel header directory] ),
	    [CFLAGS="$CFLAGS -I$withval -I${withval}/../arch/arm/include -I${withval}/include"])

bufmgr_dir=${libdir}/bufmgr
AC_SUBST(bufmgr_dir)

AC_OUTPUT([Makefile src/Makefile])
