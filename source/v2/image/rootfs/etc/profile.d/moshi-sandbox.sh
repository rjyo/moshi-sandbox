# Moshi sandbox banner: once per login shell, on a terminal.
if [ -t 1 ] && [ -z "$MOSHI_SANDBOX_BANNER" ]; then
	export MOSHI_SANDBOX_BANNER=1
	# The Moshi cat (scripts/generate-ascii-cat.ts at 32x10), when the whole
	# banner fits above the keyboard.
	size=$(stty size 2>/dev/null)
	rows=${size%% *} cols=${size##* }
	if [ "${cols:-0}" -ge 40 ] && [ "${rows:-0}" -ge 19 ] && [ -r /usr/share/moshi/cat-center.txt ]; then
		printf '\033[32m'
		sed 's/^/      /' /usr/share/moshi/cat-center.txt
		printf '\033[0m'
	fi
	printf '\n  \033[1mA real Linux kernel, on your phone.\033[0m\n'
	printf '  \033[2mOnline, and your files stay. Try:\033[0m\n\n'
	printf '    \033[36mhtop\033[0m           live processes (q quits)\n'
	printf '    \033[36mtmux\033[0m           then Ctrl-b %%: split panes\n'
	printf '    \033[36mmoshi-gl\033[0m       OpenGL on the GPU\n'
	printf '    \033[36mmoshi-web\033[0m      a web page in Moshi\n'
	printf '    \033[36mapk add git\033[0m    install packages\n'
	printf '    \033[36mmoshi-tour\033[0m     speed, colors, images\n\n'
	unset size rows cols
fi
