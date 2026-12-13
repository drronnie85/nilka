-- Приклад пакета nilka: застосунок + ярлик на робочому столі + сервіс (вимкнений).
-- Зібрати: python tools/mkpkg.py packages/hello  ->  build/packages/hello-1.0.zip
-- Без функції install() усе зробило б типове встановлення (app/ -> app_dir, desktop, services);
-- тут — явно, для прикладу.
return {
    name = "hello",
    version = "1.0",
    title = { en = "Hello", uk = "Привіт" },
    desc = { en = "Example package: app, shortcut, service", uk = "Приклад пакета: застосунок, ярлик, сервіс" },
    author = "nilka",
    main = "hello.lua",

    install = function(pkg)
        pkg.copy("app")                         -- app/ -> pkg.app_dir (/home/apps/hello)
        pkg.desktop("hello.lua")                -- ярлик на робочому столі
        pkg.service("hello-beat", "beat.lua", { enabled = false, restart = "on-failure",
            desc = "Hello package heartbeat" })
        pkg.log("installed to " .. pkg.app_dir)
    end,

    upgrade = function(pkg, old)
        pkg.log("upgrade from " .. old)
        pkg.copy("app")
        pkg.desktop("hello.lua")
        pkg.service("hello-beat", "beat.lua", { enabled = false, restart = "on-failure" })
    end,

    remove = function(pkg)
        pkg.log("bye from " .. pkg.app_dir)
    end,
}
