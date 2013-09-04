
AC_PREREQ(2.60)

AC_INIT([libtbm-msm8974],
	version-1.0.4,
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

# Enable quiet compiles on automake 1.11.
m4_ifdef([AM_SILENT_RULES], [AM_SILENT_RULES([yes])])


PKG_CHECK_MODULES(LIBTBM, [libtbm])
PKG_CHECK_MODULES(LIBDRM, libdrm)

LIBTBM_MSM_CFLAGS="$LIBDRM_CFLAGS $LIBTBM_CFLAGS "
LIBTBM_MSM_LIBS="$LIBDRM_LIBS $LIBTBM_LIBS "
AC_SUBST(LIBTBM_MSM_CFLAGS)
AC_SUBST(LIBTBM_MSM_LIBS)

AC_ARG_ENABLE(cache,
	      AC_HELP_STRING([--disable-genlock], [Disable Genlock support]),
	      [CACHE=no],
	      [CACHE=yes])

CACHE=yes

if test "$CACHE" = yes; then
       AC_DEFINE(USE_CACHE, 1, [Cache Control supported])
fi



AC_ARG_WITH([genlock],
	    AC_HELP_STRING([--with-genlock=@<:@dir@:>@],
			   [Specify the location of the Adreno driver]),
			   [genlockprefix=$withval],
	    [genlockprefix=${SYSROOT}/${prefix}])

AC_ARG_ENABLE(genlock,
	      AC_HELP_STRING([--disable-genlock], [Disable Genlock support]),
	      [GENLOCK=no],
	      [GENLOCK=yes])

GENLOCK=yes

if test "$GENLOCK" = yes; then
       AC_MSG_CHECKING([for Genlock])
       if test -f "${genlockprefix}/include/genlock.h"; then
		AC_MSG_RESULT([yes])
		CFLAGS="$CFLAGS -I${genlockprefix}/include"
		LIBS="$LIBS -L${genlockprefix}/lib -lgenlock"
		AC_DEFINE(USE_GENLOCK, 1, [Genlock supported])
       else
		AC_MSG_RESULT([no])
		AC_MSG_ERROR([Could not find an Genlock development tree])
		GENLOCK=no
       fi
fi

AC_ARG_WITH(kernel-headers,
	    AC_HELP_STRING([--with-kernel-headers=DIR],
			   [Kernel header directory] ),
	    [CFLAGS="$CFLAGS -I$withval -I${withval}/../arch/arm/include -I${withval}/include"])

bufmgr_dir=${libdir}/bufmgr
AC_SUBST(bufmgr_dir)

AC_OUTPUT([
	Makefile
	src/Makefile])

