@echo off
cd /d "%~dp0.."
echo Deploying website/ to Cloudflare Pages (project: nevo-website -> https://nevoip.top)...
call npx.cmd --yes wrangler@3 pages deploy website --project-name=nevo-website --branch=main --commit-dirty=true
pause